// Fetches the official VISE 0.7.1 Windows bundle and keeps only the files the installer needs,
// in .\vise. Every byte is checked against the SHA-256 that GitHub lists for the release.
const fs = require("fs"), path = require("path"), zlib = require("zlib"), crypto = require("crypto");
const URL_ = "https://github.com/letilav0/VISE/releases/download/v0.7.1/VISE-Runner-Bundle-0.7.1-windows-x64.zip";
const SHA = "fe435141e72282498aea1e2e82fd5a4058b3642964179a5935f323ef9100d2ad";
const WANT = ["profiles/1.0.2.1.json", "profiles/natives.1.0.2.1.json", "licenses/VISE.txt", "licenses/vicehook.txt",
              "vise_core.dll", "xinput1_4.dll"];
(async () => {
    const b = Buffer.from(await (await fetch(URL_)).arrayBuffer());
    if (crypto.createHash("sha256").update(b).digest("hex") !== SHA) throw new Error("SHA-256 mismatch");
    let e = b.length - 22;
    while (b.readUInt32LE(e) !== 0x06054b50) e--;
    const n = b.readUInt16LE(e + 10);
    let p = b.readUInt32LE(e + 16), got = 0;
    for (let i = 0; i < n; i++) {
        const method = b.readUInt16LE(p + 10), size = b.readUInt32LE(p + 20), nl = b.readUInt16LE(p + 28);
        const at = b.readUInt32LE(p + 42), name = b.toString("utf8", p + 46, p + 46 + nl);
        p += 46 + nl + b.readUInt16LE(p + 30) + b.readUInt16LE(p + 32);
        const want = WANT.find(w => name === w || name.endsWith("/" + w) && name.split("/").length === w.split("/").length + 1);
        if (!want) continue;
        const s = at + 30 + b.readUInt16LE(at + 26) + b.readUInt16LE(at + 28), raw = b.subarray(s, s + size);
        const to = path.join(__dirname, "vise", want);
        fs.mkdirSync(path.dirname(to), { recursive: true });
        fs.writeFileSync(to, method === 8 ? zlib.inflateRawSync(raw) : raw);
        got++;
    }
    if (got !== WANT.length) throw new Error("only " + got + " files found");
    console.log("ok", got, "files");
})().catch(e => { console.error(e.message); process.exit(1); });
