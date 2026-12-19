// Puts a release together in .\release: catalog.json and files\. usage: node make_release.js [BumMods.exe]
// Reads mods.json (texts, versions) and the built plugins. The serial goes up by one each time
// something really changed; "version" must go up whenever a mod's files change.
const fs = require("fs"), path = require("path"), crypto = require("crypto");
const here = __dirname, out = path.join(here, "release"), files = path.join(out, "files");
fs.mkdirSync(files, { recursive: true });
const sha = b => crypto.createHash("sha256").update(b).digest("hex");
const mods = JSON.parse(fs.readFileSync(path.join(here, "mods.json"), "utf8"));
const old = fs.existsSync(path.join(out, "catalog.json")) ? JSON.parse(fs.readFileSync(path.join(out, "catalog.json"), "utf8")) : null;
const put = (from, name) => { const b = fs.readFileSync(path.resolve(here, from)); fs.writeFileSync(path.join(files, name), b); return { url: "files/" + name, sha256: sha(b), size: b.length }; };

const cat = { schema: 1, serial: old ? old.serial : 1, app: old ? old.app : { version: "0.0.0", url: "", sha256: "", notes: "" }, packages: [], ...(mods.viseSkip && { viseSkip: mods.viseSkip }) };
for (const m of mods.packages) {
    const p = { ...m, files: [] };
    for (const f of m.files) {
        const ext = path.extname(f.path), base = path.basename(f.path, ext).replace(/ /g, "-");
        const r = put(f.from, base + "-" + m.version + ext);
        const was = old && old.packages.find(x => x.id === m.id), wf = was && was.files.find(x => x.path === f.path);
        if (wf && wf.sha256 !== r.sha256 && was.version === m.version && !process.env.BUM_SAME_VERSION) throw new Error(m.id + ": file changed but version is still " + m.version);
        p.files.push({ path: f.path, ...r, ...(f.keep && { keep: true }), ...(f.mark && { mark: f.mark }) });
    }
    if (m.art) p.art = put(m.art, m.id + "-" + sha(fs.readFileSync(path.join(here, m.art))).slice(0, 8) + path.extname(m.art));
    cat.packages.push(p);
}
if (process.argv[2]) {
    const v = /AssemblyVersion\("(\d+\.\d+\.\d+)/.exec(fs.readFileSync(path.join(here, "App.cs"), "utf8"))[1];
    cat.app = { version: v, ...put(process.argv[2], "BumMods-" + v + ".exe"), notes: mods.appNotes || "" };
    fs.copyFileSync(process.argv[2], path.join(out, "BumMods.exe"));
}
if (old && JSON.stringify(old) !== JSON.stringify(cat)) cat.serial = old.serial + 1;
fs.writeFileSync(path.join(out, "catalog.json"), JSON.stringify(cat, null, 1));
console.log("serial", cat.serial, cat.packages.map(p => p.id + " " + p.version).join(", "), "app", cat.app.version);
