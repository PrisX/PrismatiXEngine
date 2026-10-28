// FNV-1a 64-bit. Keeping the exact historical bytes and output preserves
// Story operation and asset identities.
//
// parseStory hashes every line, mostly CJK text, so this is on its hot path.
// Each UTF-16 code unit becomes its UTF-8 bytes in one integer, as
// TextEncoder would encode it (a lone surrogate is U+FFFD), with no encoder
// call or buffer. The state is two int32 halves: multiplying by the prime
// 2^40 + 0x1b3 modulo 2^64 is the low half times 0x1b3 in 16-bit pieces (so
// the carry is exact) and Math.imul for the high half. About 40% faster than
// encodeInto with floating-point limbs on CJK lines, 20% on ASCII.

export function fnv1a64(input: string): string {
  let low = 0x84222325 | 0;
  let high = 0xcbf29ce4 | 0;
  const length = input.length;
  for (let index = 0; index < length; index += 1) {
    let code = input.charCodeAt(index);
    let bytes: number;
    let count: number;
    if (code < 0x80) {
      bytes = code;
      count = 1;
    } else if (code < 0x800) {
      bytes = ((0xc0 | (code >>> 6)) << 8) | (0x80 | (code & 0x3f));
      count = 2;
    } else {
      if (code >= 0xd800 && code <= 0xdfff) {
        const next = index + 1 < length ? input.charCodeAt(index + 1) : 0;
        if (code <= 0xdbff && next >= 0xdc00 && next <= 0xdfff) {
          code = 0x10000 + ((code - 0xd800) << 10) + (next - 0xdc00);
          index += 1;
        } else {
          code = 0xfffd;
        }
      }
      if (code >= 0x10000) {
        bytes = ((0xf0 | (code >>> 18)) << 24) | ((0x80 | ((code >>> 12) & 0x3f)) << 16) |
          ((0x80 | ((code >>> 6) & 0x3f)) << 8) | (0x80 | (code & 0x3f));
        count = 4;
      } else {
        bytes = ((0xe0 | (code >>> 12)) << 16) | ((0x80 | ((code >>> 6) & 0x3f)) << 8) |
          (0x80 | (code & 0x3f));
        count = 3;
      }
    }
    for (let shift = (count - 1) * 8; shift >= 0; shift -= 8) {
      low ^= (bytes >>> shift) & 0xff;
      const product = (low & 0xffff) * 0x1b3;
      const carry = (low >>> 16) * 0x1b3 + (product >>> 16);
      high = (Math.imul(high, 0x1b3) + (carry >>> 16) + (low << 8)) | 0;
      low = (carry << 16) | (product & 0xffff);
    }
  }
  return (high >>> 0).toString(16).padStart(8, "0") + (low >>> 0).toString(16).padStart(8, "0");
}
