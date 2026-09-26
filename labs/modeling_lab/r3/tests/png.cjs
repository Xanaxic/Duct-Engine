const zlib = require('node:zlib');

const signature = Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]);
const crcTable = Array.from({ length: 256 }, (_, index) => {
  let value = index;
  for (let bit = 0; bit < 8; bit++) value = value & 1 ? 0xedb88320 ^ value >>> 1 : value >>> 1;
  return value >>> 0;
});

function crc32(buffer) {
  let value = 0xffffffff;
  for (const byte of buffer) value = crcTable[(value ^ byte) & 255] ^ value >>> 8;
  return (value ^ 0xffffffff) >>> 0;
}

function chunk(type, payload) {
  const name = Buffer.from(type, 'ascii');
  const length = Buffer.alloc(4);
  length.writeUInt32BE(payload.length);
  const crc = Buffer.alloc(4);
  crc.writeUInt32BE(crc32(Buffer.concat([name, payload])));
  return Buffer.concat([length, name, payload, crc]);
}

function paeth(a, b, c) {
  const prediction = a + b - c;
  const da = Math.abs(prediction - a), db = Math.abs(prediction - b), dc = Math.abs(prediction - c);
  return da <= db && da <= dc ? a : db <= dc ? b : c;
}

function decode(buffer) {
  if (!buffer.subarray(0, 8).equals(signature)) throw new Error('Invalid PNG signature');
  let width = 0, height = 0, channels = 0;
  const compressed = [];
  for (let offset = 8; offset < buffer.length;) {
    const length = buffer.readUInt32BE(offset);
    const type = buffer.toString('ascii', offset + 4, offset + 8);
    const payload = buffer.subarray(offset + 8, offset + 8 + length);
    if (type === 'IHDR') {
      width = payload.readUInt32BE(0);
      height = payload.readUInt32BE(4);
      if (payload[8] !== 8 || ![2, 6].includes(payload[9])) throw new Error('Expected 8-bit RGB(A) PNG');
      channels = payload[9] === 6 ? 4 : 3;
    }
    if (type === 'IDAT') compressed.push(payload);
    offset += length + 12;
  }
  const bytes = zlib.inflateSync(Buffer.concat(compressed));
  const data = Buffer.alloc(width * height * 4);
  const stride = width * channels;
  let source = 0, previous = Buffer.alloc(stride);
  for (let row = 0; row < height; row++) {
    const filter = bytes[source++];
    const current = Buffer.alloc(stride);
    for (let column = 0; column < stride; column++) {
      const raw = bytes[source++];
      const left = column >= channels ? current[column - channels] : 0;
      const above = previous[column];
      const upperLeft = column >= channels ? previous[column - channels] : 0;
      const predictor = filter === 0 ? 0 : filter === 1 ? left : filter === 2 ? above :
        filter === 3 ? Math.floor((left + above) / 2) : paeth(left, above, upperLeft);
      if (filter < 0 || filter > 4) throw new Error('Unsupported PNG filter');
      current[column] = (raw + predictor) & 255;
    }
    for (let column = 0; column < width; column++) {
      const target = (row * width + column) * 4;
      current.copy(data, target, column * channels, column * channels + 3);
      data[target + 3] = channels === 4 ? current[column * channels + 3] : 255;
    }
    previous = current;
  }
  return { width, height, data };
}

function encode(png) {
  const header = Buffer.alloc(13);
  header.writeUInt32BE(png.width, 0);
  header.writeUInt32BE(png.height, 4);
  header[8] = 8;
  header[9] = 6;
  const rows = Buffer.alloc(png.height * (png.width * 4 + 1));
  for (let row = 0; row < png.height; row++) {
    png.data.copy(rows, row * (png.width * 4 + 1) + 1, row * png.width * 4,
      (row + 1) * png.width * 4);
  }
  return Buffer.concat([signature, chunk('IHDR', header), chunk('IDAT', zlib.deflateSync(rows)),
    chunk('IEND', Buffer.alloc(0))]);
}

module.exports = { decode, encode };
