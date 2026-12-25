// Writes <file>.br and <file>.gz beside each file of a browser build, for tools/web_serve.py.
//
//     node tools/web_compress.js <file>...
//
// Brotli is a quarter smaller, but browsers only take it over https and from localhost. The highest level only costs time here:
// what is packed tighter isn't slower to unpack, some 50 ms for all files of the game.
const fs = require("fs"), zlib = require("zlib");
const { BROTLI_PARAM_QUALITY, BROTLI_MAX_QUALITY, BROTLI_PARAM_LGWIN, BROTLI_MAX_WINDOW_BITS } = zlib.constants;

for (const file of process.argv.slice(2)) {
	const content = fs.readFileSync(file);
	const write = suffix => (error, packed) => {
		if (error) {
			throw error;
		}
		fs.writeFileSync(file + suffix, packed);
	};
	zlib.brotliCompress(content, { params: { [BROTLI_PARAM_QUALITY]: BROTLI_MAX_QUALITY, [BROTLI_PARAM_LGWIN]: BROTLI_MAX_WINDOW_BITS } }, write(".br"));
	zlib.gzip(content, { level: zlib.constants.Z_BEST_COMPRESSION }, write(".gz"));
}
