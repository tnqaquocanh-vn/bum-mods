// icon.png -> icon.ico
const fs = require("fs"), dir = process.argv[2];
const png = fs.readFileSync(dir + "/icon.png"), h = Buffer.alloc(22);
h.writeUInt16LE(1, 2); h.writeUInt16LE(1, 4); h.writeUInt16LE(1, 10); h.writeUInt16LE(32, 12);
h.writeUInt32LE(png.length, 14); h.writeUInt32LE(22, 18);
fs.writeFileSync(dir + "/icon.ico", Buffer.concat([h, png]));
