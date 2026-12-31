//! Unpacks WOFF and WOFF2 fonts while building, so programs only ever have to
//! read plain TrueType or OpenType files.

type Out<T> = Option<T>;

struct Read<'a> {
    d: &'a [u8],
    at: usize,
}
impl<'a> Read<'a> {
    fn new(d: &'a [u8]) -> Self { Read { d, at: 0 } }
    fn take(&mut self, n: usize) -> Out<&'a [u8]> {
        let s = self.d.get(self.at..self.at.checked_add(n)?)?;
        self.at += n;
        Some(s)
    }
    fn u8(&mut self) -> Out<u8> { Some(self.take(1)?[0]) }
    fn u16(&mut self) -> Out<u16> { let b = self.take(2)?; Some(u16::from_be_bytes([b[0], b[1]])) }
    fn i16(&mut self) -> Out<i16> { Some(self.u16()? as i16) }
    fn u32(&mut self) -> Out<u32> { let b = self.take(4)?; Some(u32::from_be_bytes([b[0], b[1], b[2], b[3]])) }
    /// The length encoding of WOFF2's table list.
    fn base128(&mut self) -> Out<usize> {
        let mut v = 0usize;
        for _ in 0..5 {
            let b = self.u8()?;
            v = v << 7 | (b & 127) as usize;
            if b & 128 == 0 { return Some(v); }
        }
        None
    }
    /// The number encoding of its glyph streams.
    fn short(&mut self) -> Out<usize> {
        Some(match self.u8()? {
            253 => self.u16()? as usize,
            255 => self.u8()? as usize + 253,
            254 => self.u8()? as usize + 506,
            b => b as usize,
        })
    }
}

const TAGS: &[u8; 252] = b"cmapheadhheahmtxmaxpnameOS/2postcvt fpgmglyflocaprepCFF VORGEBDTEBLCgasphdmxkernLTSHPCLTVDMXvheavmtxBASEGDEFGPOSGSUBEBSCJSTFMATHCBDTCBLCCOLRCPALSVG sbixacntavarbdatblocbslncvarfdscfeatfmtxfvargvarhstyjustlcarmortmorxopbdproptrakZapfSilfGlatGlocFeatSill";

/// Plain font data for a packed one, or `None` if the file is broken.
pub fn unpack(d: &[u8]) -> Out<Vec<u8>> {
    match d.get(..4)? {
        b"wOF2" => woff2(d),
        b"wOFF" => woff(d),
        _ => Some(d.to_vec()),
    }
}

fn woff(d: &[u8]) -> Out<Vec<u8>> {
    let mut r = Read::new(d);
    r.at = 4;
    let flavor = r.u32()?;
    r.at = 12;
    let n = r.u16()?;
    r.at = 44;
    let mut tables = Vec::new();
    for _ in 0..n {
        let tag = r.take(4)?.try_into().ok()?;
        let (at, packed, size) = (r.u32()? as usize, r.u32()? as usize, r.u32()? as usize);
        r.u32()?;
        let data = d.get(at..at.checked_add(packed)?)?;
        tables.push((tag, if packed < size { inflate(data.get(2..)?, size)? } else { data.to_vec() }));
    }
    Some(build(flavor, tables))
}

fn woff2(d: &[u8]) -> Out<Vec<u8>> {
    let mut r = Read::new(d);
    r.at = 4;
    let flavor = r.u32()?;
    if flavor == 0x7474_6366 { return None; }
    r.at = 12;
    let n = r.u16()?;
    r.at = 20;
    let packed = r.u32()? as usize;
    r.at = 48;
    let mut list: Vec<([u8; 4], bool, usize, usize)> = Vec::new();
    for _ in 0..n {
        let flags = r.u8()?;
        let tag: [u8; 4] = if flags & 63 == 63 { r.take(4)?.try_into().ok()? } else { let i = (flags & 63) as usize * 4; TAGS.get(i..i + 4)?.try_into().ok()? };
        let version = flags >> 6;
        let changed = if &tag == b"glyf" || &tag == b"loca" { version == 0 } else { version != 0 };
        let size = r.base128()?;
        let len = if changed { r.base128()? } else { size };
        list.push((tag, changed, size, len));
    }
    let mut plain = Vec::new();
    let mut input = r.take(packed)?;
    brotli_decompressor::BrotliDecompress(&mut input, &mut plain).ok()?;
    let mut all = Read::new(&plain);
    let mut raw = Vec::new();
    for t in &list { raw.push((t.0, t.1, all.take(t.3)?)); }
    let find = |tag: &[u8; 4]| raw.iter().find(|t| &t.0 == tag);
    let mut glyf = None;
    if let Some((_, true, data)) = find(b"glyf") { glyf = Some(glyphs(data)?); }
    let mut tables = Vec::new();
    for (tag, changed, data) in &raw {
        let out = match (&tag[..], changed) {
            (b"glyf", true) => glyf.as_ref()?.0.clone(),
            (b"loca", true) => glyf.as_ref()?.1.clone(),
            (b"hmtx", true) => {
                let hhea = find(b"hhea")?.2;
                let count = u16::from_be_bytes(hhea.get(34..36)?.try_into().ok()?) as usize;
                margins(data, count, &glyf.as_ref()?.2)?
            }
            (_, true) => return None,
            _ => data.to_vec(),
        };
        tables.push((*tag, out));
    }
    Some(build(flavor, tables))
}

/// Undoes the reordering WOFF2 applies to outlines. Returns the glyphs, where
/// each starts, and the left edge of each.
fn glyphs(d: &[u8]) -> Out<(Vec<u8>, Vec<u8>, Vec<i16>)> {
    let mut r = Read::new(d);
    r.u16()?;
    let options = r.u16()?;
    let (count, long) = (r.u16()? as usize, r.u16()? != 0);
    let mut size = [0usize; 7];
    for s in &mut size { *s = r.u32()? as usize; }
    let [mut contours, mut points, mut flags, mut coords, mut parts, mut boxes, mut code] = {
        let mut v = Vec::new();
        for s in size { v.push(Read::new(r.take(s)?)); }
        <[Read; 7]>::try_from(v).ok()?
    };
    let overlap = if options & 1 != 0 { r.take(count.div_ceil(8))? } else { &[] };
    let has_box = boxes.take(count.div_ceil(32) * 4)?;
    let (mut out, mut loca, mut left) = (Vec::new(), Vec::new(), Vec::new());
    let place = |at: usize, loca: &mut Vec<u8>| if long { loca.extend((at as u32).to_be_bytes()) } else { loca.extend(((at / 2) as u16).to_be_bytes()) };
    for g in 0..count {
        place(out.len(), &mut loca);
        let n = contours.i16()?;
        let boxed = has_box[g / 8] >> (7 - g % 8) & 1 != 0;
        if n == 0 { left.push(0); continue; }
        out.extend(n.to_be_bytes());
        if n < 0 {
            let b = boxes.take(8)?;
            left.push(i16::from_be_bytes([b[0], b[1]]));
            out.extend(b);
            let mut has_code = false;
            loop {
                let f = parts.u16()?;
                let len = 2 + if f & 1 != 0 { 4 } else { 2 } + if f & 8 != 0 { 2 } else if f & 0x40 != 0 { 4 } else if f & 0x80 != 0 { 8 } else { 0 };
                out.extend(f.to_be_bytes());
                out.extend(parts.take(len)?);
                has_code |= f & 0x100 != 0;
                if f & 0x20 == 0 { break; }
            }
            if has_code { let k = coords.short()?; out.extend((k as u16).to_be_bytes()); out.extend(code.take(k)?); }
        } else {
            let mut ends = Vec::new();
            let mut total = 0;
            for _ in 0..n { total += points.short()?; ends.push(total.checked_sub(1)? as u16); }
            let mut p: Vec<(i32, i32, bool)> = Vec::new();
            let (mut x, mut y) = (0i32, 0i32);
            for _ in 0..total {
                let f = flags.u8()?;
                let k = (f & 127) as i32;
                let sign = |bit: i32, v: i32| if bit & 1 != 0 { v } else { -v };
                let (dx, dy) = if k < 10 { (0, sign(k, ((k & 14) << 7) + coords.u8()? as i32)) }
                    else if k < 20 { (sign(k, (((k - 10) & 14) << 7) + coords.u8()? as i32), 0) }
                    else if k < 84 { let (b, c) = (k - 20, coords.u8()? as i32); (sign(k, 1 + (b & 0x30) + (c >> 4)), sign(k >> 1, 1 + ((b & 12) << 2) + (c & 15))) }
                    else if k < 120 { let b = k - 84; let c = coords.take(2)?; (sign(k, 1 + ((b / 12) << 8) + c[0] as i32), sign(k >> 1, 1 + (((b % 12) >> 2) << 8) + c[1] as i32)) }
                    else if k < 124 { let c = coords.take(3)?; (sign(k, ((c[0] as i32) << 4) + (c[1] >> 4) as i32), sign(k >> 1, (((c[1] & 15) as i32) << 8) + c[2] as i32)) }
                    else { let c = coords.take(4)?; (sign(k, ((c[0] as i32) << 8) + c[1] as i32), sign(k >> 1, ((c[2] as i32) << 8) + c[3] as i32)) };
                x += dx; y += dy;
                p.push((x, y, f & 128 == 0));
            }
            let edge = if boxed { let b = boxes.take(8)?; [0, 2, 4, 6].map(|i| i16::from_be_bytes([b[i], b[i + 1]])) } else {
                let (xs, ys) = (|| p.iter().map(|q| q.0), || p.iter().map(|q| q.1));
                [xs().min(), ys().min(), xs().max(), ys().max()].map(|v| v.unwrap_or(0) as i16)
            };
            left.push(edge[0]);
            for v in edge { out.extend(v.to_be_bytes()); }
            for e in ends { out.extend(e.to_be_bytes()); }
            let k = coords.short()?;
            out.extend((k as u16).to_be_bytes());
            out.extend(code.take(k)?);
            let (mut fs, mut xs, mut ys) = (Vec::new(), Vec::new(), Vec::new());
            let (mut px, mut py) = (0, 0);
            for (i, q) in p.iter().enumerate() {
                let mut f = q.2 as u8;
                if i == 0 && overlap.get(g / 8).is_some_and(|b| b >> (7 - g % 8) & 1 != 0) { f |= 64; }
                let mut put = |v: i32, to: &mut Vec<u8>, short: u8, same: u8| match v {
                    0 => f |= same,
                    v if v.abs() < 256 => { f |= short; if v > 0 { f |= same; } to.push(v.unsigned_abs() as u8); }
                    v => to.extend((v as i16).to_be_bytes()),
                };
                put(q.0 - px, &mut xs, 2, 16);
                put(q.1 - py, &mut ys, 4, 32);
                (px, py) = (q.0, q.1);
                fs.push(f);
            }
            out.extend(fs); out.extend(xs); out.extend(ys);
        }
        while out.len() % 4 != 0 { out.push(0); }
    }
    place(out.len(), &mut loca);
    Some((out, loca, left))
}

fn margins(d: &[u8], count: usize, left: &[i16]) -> Out<Vec<u8>> {
    let mut r = Read::new(d);
    let flags = r.u8()?;
    let mut wide = Vec::new();
    for _ in 0..count { wide.push(r.u16()?); }
    let mut out = Vec::new();
    for (i, edge) in left.iter().enumerate() {
        if i < count { out.extend(wide[i].to_be_bytes()); }
        let known = flags & if i < count { 1 } else { 2 } != 0;
        out.extend(if known { *edge } else { r.i16()? }.to_be_bytes());
    }
    Some(out)
}

fn build(flavor: u32, mut tables: Vec<([u8; 4], Vec<u8>)>) -> Vec<u8> {
    tables.sort_by_key(|t| t.0);
    let n = tables.len() as u16;
    let log = 15 - n.max(1).leading_zeros() as u16;
    let mut out = flavor.to_be_bytes().to_vec();
    for v in [n, 16 << log, log, n.wrapping_mul(16).wrapping_sub(16 << log)] { out.extend(v.to_be_bytes()); }
    let mut at = 12 + 16 * tables.len();
    let sum = |d: &[u8]| d.chunks(4).fold(0u32, |a, c| a.wrapping_add((0..4).fold(0, |v, i| v << 8 | c.get(i).copied().unwrap_or(0) as u32)));
    for (tag, d) in &mut tables {
        if tag == b"head" && d.len() >= 12 { d[8..12].fill(0); }
        out.extend(*tag);
        for v in [sum(d), at as u32, d.len() as u32] { out.extend(v.to_be_bytes()); }
        at += d.len().next_multiple_of(4);
    }
    let mut head = None;
    for (tag, d) in &tables {
        if tag == b"head" { head = Some(out.len() + 8); }
        out.extend(d);
        while out.len() % 4 != 0 { out.push(0); }
    }
    if let Some(h) = head {
        let v = 0xB1B0_AFBAu32.wrapping_sub(sum(&out));
        if h + 4 <= out.len() { out[h..h + 4].copy_from_slice(&v.to_be_bytes()); }
    }
    out
}

fn inflate(d: &[u8], size: usize) -> Out<Vec<u8>> {
    struct Bits<'a> { d: &'a [u8], at: usize }
    impl Bits<'_> {
        fn get(&mut self, n: u32) -> Out<usize> {
            let mut v = 0;
            for i in 0..n { v |= ((*self.d.get(self.at / 8)? >> (self.at % 8) & 1) as usize) << i; self.at += 1; }
            Some(v)
        }
        fn symbol(&mut self, t: &([usize; 16], Vec<usize>)) -> Out<usize> {
            let (mut code, mut first, mut at) = (0usize, 0usize, 0usize);
            for n in 1..16 {
                code |= self.get(1)?;
                if code < first + t.0[n] { return t.1.get(at + code - first).copied(); }
                at += t.0[n];
                first = (first + t.0[n]) << 1;
                code <<= 1;
            }
            None
        }
    }
    fn tree(size: &[usize]) -> ([usize; 16], Vec<usize>) {
        let mut count = [0; 16];
        for &s in size { if s > 0 { count[s] += 1; } }
        let mut order: Vec<usize> = (0..size.len()).filter(|&i| size[i] > 0).collect();
        order.sort_by_key(|&i| (size[i], i));
        (count, order)
    }
    let mut b = Bits { d, at: 0 };
    let mut out = Vec::with_capacity(size);
    loop {
        let last = b.get(1)? == 1;
        let (lit, far) = match b.get(2)? {
            0 => {
                b.at = b.at.next_multiple_of(8);
                let n = b.get(16)?;
                b.get(16)?;
                for _ in 0..n { out.push(b.get(8)? as u8); }
                if last { return Some(out); }
                continue;
            }
            1 => {
                let v: Vec<usize> = (0..288).map(|i| match i { 0..=143 => 8, 144..=255 => 9, 256..=279 => 7, _ => 8 }).collect();
                (tree(&v), tree(&[5; 30]))
            }
            2 => {
                let (nl, nd, nc) = (b.get(5)? + 257, b.get(5)? + 1, b.get(4)? + 4);
                let mut v = vec![0; 19];
                for &i in [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15].iter().take(nc) { v[i] = b.get(3)?; }
                let t = tree(&v);
                v.clear();
                while v.len() < nl + nd {
                    let (value, n) = match b.symbol(&t)? {
                        16 => (*v.last()?, 3 + b.get(2)?),
                        17 => (0, 3 + b.get(3)?),
                        18 => (0, 11 + b.get(7)?),
                        s => (s, 1),
                    };
                    v.extend(std::iter::repeat_n(value, n));
                }
                (tree(&v[..nl]), tree(&v[nl..]))
            }
            _ => return None,
        };
        loop {
            let s = b.symbol(&lit)?;
            if s < 256 { out.push(s as u8); continue; }
            if s == 256 { break; }
            let k = s - 257;
            let len = if k < 8 { k + 3 } else if k == 28 { 258 } else { let e = (k / 4 - 1) as u32; ((4 + k % 4) << e) + 3 + b.get(e)? };
            let f = b.symbol(&far)?;
            let back = if f < 4 { f + 1 } else { let e = (f / 2 - 1) as u32; ((2 + f % 2) << e) + 1 + b.get(e)? };
            for _ in 0..len { out.push(*out.get(out.len().checked_sub(back)?)?); }
            if out.len() > size + 258 { return None; }
        }
        if last { return Some(out); }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn inflates() {
        // One block with fixed codes, one stored.
        assert_eq!(inflate(&[0x4b, 0x4c, 0x4a, 0x4e, 0x04, 0x23, 0x00], 9).unwrap(), b"abcabcabc");
        assert_eq!(inflate(&[1, 3, 0, 252, 255, b'r', b'e', b'v'], 3).unwrap(), b"rev");
    }

    #[test]
    fn broken_fonts_are_refused() {
        let mut seed = 1u64;
        for n in 0..20_000 {
            let mut d: Vec<u8> = (0..n % 300).map(|_| { seed = seed.wrapping_mul(6364136223846793005).wrapping_add(1); (seed >> 40) as u8 }).collect();
            for (i, b) in [&b"wOFF"[..], b"wOF2"][n % 2].iter().enumerate() { if i < d.len() { d[i] = *b; } }
            if d.len() > 13 { (d[12], d[13]) = (0, (n % 5) as u8); }
            unpack(&d);
            glyphs(&d);
            inflate(&d, 1000);
        }
    }
}
