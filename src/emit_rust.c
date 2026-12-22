#include "emit.h"
#include "format.h"
#include "cpu.h"
#include "polynomial.h"
#include "rust_target.h"
#include "table.h"

#include <inttypes.h>

/*
 * Rust modules. The register layout, tables, folding constants and reference
 * results are shared with C. The module supplies the namespace for the API.
 */
static void emit_rust_next(const struct gen *g)
{
    bool right = g->m.refin;
    unsigned int t = g->tbits;
    const char *op = right ? ">>" : "<<";
    const char *poly = rconst(g, right ? reflect(g->m.poly, g->m.width) : g->m.poly << g->shift);

    emit("/// Add one byte to the running state.\n"
         "#[inline]\n"
         "pub const fn next(crc: ${type}, byte: u8) -> ${type} {\n");
    if (g->algo == ALGO_XOR_SHIFT) {
        emit_shift_next(g);
        emit("}\n\n");
        return;
    }
    emit(g->algo == ALGO_BITWISE ? "let mut crc = crc ^ " : "let x = crc ^ ");
    if (t == 8) {
        emit("byte;\n");
    } else if (right) {
        emit("byte as ${type};\n");
    } else {
        emit("((byte as ${type}) << %u);\n", t - 8);
    }
    switch (g->algo) {
    case ALGO_BITWISE:
        emit("let mut i = 0;\n"
             "while i < 8 {\n"
                 "let bit = crc & %s;\n"
                 "let feedback = if bit != 0 { %s } else { 0 };\n"
                 "crc = (crc %s 1) ^ feedback;\n"
                 "i += 1;\n"
             "}\n"
             "crc\n", right ? "1" : rconst(g, (reg_t)1 << (t - 1)), poly, op);
        break;
    case ALGO_NIBBLE:
        for (unsigned int i = 0; i < 2; i++) {
            emit("%s(x %s 4) ^ TABLE[(%s) as usize]%s\n", i ? "" : "let x = ", op,
                 right ? "x & 15" : str("x >> %u", t - 4), i ? "" : ";");
        }
        break;
    default:
        if (t == 8) {
            emit("TABLE[x as usize]\n");
        } else {
            emit("(x %s 8) ^ TABLE[(%s) as usize]\n", op,
                 right ? "x & 255" : str("x >> %u", t - 8));
        }
    }
    emit("}\n\n");
}

/* Split the input word in message order, so each table index fits in a byte. */
static void emit_rust_word(const struct gen *g, unsigned int bytes, unsigned int part)
{
    const char *endian = g->m.refin ? "le" : "be";
    unsigned int shift = !g->m.refin && bytes == 8 ? 64 - g->tbits : 0;
    unsigned int i;

    emit("#[inline]\n"
         "fn %s(x: u%u) -> %s {\n",
         part ? "word_skip" : "word", bytes * 8, bytes == 8 ? "u64" : g->crc_type);
    bool split = uses_clmul(g) && !part;
    if (part || split) {
        emit_table_parts(g, part ? part : 1, part ? 8 : 7);
        emit("\n");
    }
    emit(    "let b = x.to_%s_bytes();\n", endian);
    if (bytes == 8 && g->tbits < 64) emit("let crc = ");
    for (i = 0; i < bytes; i++) {
        unsigned int base = (bytes - i - 1) * 256;
        const char *table = split && base ? "WORDS" : "TABLE";
        if (split && base) base -= 256;
        emit("%s%s[%sb[%u] as usize]%s\n", i ? "\t^ " : "", table,
             base ? str("%u + ", base) : "", i, i + 1 < bytes ? "" :
             bytes == 8 && g->tbits < 64 ? ";" : "");
    }
    if (bytes == 8 && g->tbits < 64) {
        emit("%s\n", shift ? str("(crc as u64) << %u", shift) : "crc as u64");
    }
    emit("}\n\n");
}

static void emit_rust_interleaved(const struct gen *g)
{
    unsigned int n = g->interleave;
    unsigned int group = n * 8;

    if (n > 1) {
        emit("let data = {\n"
                 "let mut data = data;\n"
                 "if data.len() >= %u {\n"
                     "let mut lanes = [0u64; %u];\n"
                     "lanes[0] = c;\n"
                     "while data.len() >= %u {\n"
                         "let (group, rest) = data.split_at(%u);\n"
                         "for (lane, bytes) in lanes.iter_mut().zip(group.chunks_exact(8)) {\n"
                             "*lane = word_skip(*lane ^ load(bytes));\n"
                         "}\n"
                         "data = rest;\n"
                     "}\n"
                     "let (last, rest) = data.split_at(%u);\n"
                     "c = 0;\n"
                     "for (lane, bytes) in lanes.iter().zip(last.chunks_exact(8)) {\n"
                         "c = word(c ^ *lane ^ load(bytes));\n"
                     "}\n"
                     "data = rest;\n"
                 "}\n"
                 "data\n"
             "};\n", group * 2, n, group * 2, group, group);
    }
    emit("let mut words = data.chunks_exact(8);\n"
         "for bytes in &mut words {\n"
             "c = word(c ^ load(bytes));\n"
         "}\n");
}

static void emit_rust_block_helper(bool little, bool module)
{
    if (module) emit(RUST_CLMUL);
    if (!little) {
        emit("#[cfg(target_arch = \"x86_64\")]\n"
             "#[inline]\n"
             "fn block(bytes: &[u8]) -> u128 {\n"
                 "use core::arch::x86_64::*;\n"
                 "let b: [u8; 16] = bytes.try_into().unwrap();\n"
                 "// Swap bytes, then halfwords, then reverse the four words.\n"
                 "// With SSSE3, LLVM can combine these into one byte shuffle.\n"
                 "// SAFETY: cfg above requires SSE2. All bit patterns are valid.\n"
                 "unsafe {\n"
                     "let x = core::mem::transmute::<[u8; 16], __m128i>(b);\n"
                     "let x = _mm_or_si128(_mm_slli_epi16::<8>(x), _mm_srli_epi16::<8>(x));\n"
                     "let x = _mm_or_si128(_mm_slli_epi32::<16>(x), _mm_srli_epi32::<16>(x));\n"
                     "core::mem::transmute::<__m128i, u128>(_mm_shuffle_epi32::<0x1b>(x))\n"
                 "}\n"
             "}\n\n");
        if (module) emit(RUST_CLMUL);
        emit("#[cfg(all(target_arch = \"aarch64\", target_endian = \"little\"))]\n"
             "#[inline]\n"
             "fn block(bytes: &[u8]) -> u128 {\n"
                 "use core::arch::aarch64::{uint8x16_t, vqtbl1q_u8};\n"
                 "use core::mem::transmute;\n"
                 "let b: [u8; 16] = bytes.try_into().unwrap();\n"
                 "let order = [15u8, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0];\n"
                 "// SAFETY: NEON is enabled. All bit patterns are valid for these 128-bit types.\n"
                 "unsafe {\n"
                     "let v = transmute::<[u8; 16], uint8x16_t>(b);\n"
                     "let idx = transmute::<[u8; 16], uint8x16_t>(order);\n"
                     "transmute::<uint8x16_t, u128>(vqtbl1q_u8(v, idx))\n"
                 "}\n"
             "}\n\n");
        if (module) emit(RUST_CLMUL);
        emit("#[cfg(all(target_arch = \"aarch64\", target_endian = \"big\"))]\n");
    }
    emit("#[inline]\n"
         "fn block(bytes: &[u8]) -> u128 {\n"
             "u128::from_%s_bytes(bytes.try_into().unwrap())\n"
         "}\n\n", little ? "le" : "be");
}

void emit_rust_block(bool little)
{
    emit_rust_block_helper(little, false);
}

static void emit_rust_clmul_tail(bool little, bool detect)
{
    emit("\n// Advance the first few bytes and replace the overlap in the last load.\n"
         "let tail = data.len() & 15;\n"
         "if tail != 0 {\n"
             "let last = block(&data[data.len() - 16..]);\n"
             "%s", detect ?
             "let (head, rest) = match SHUFFLE {\n"
                 "#[cfg(target_arch = \"x86_64\")]\n"
                 "true => {\n" :
             "#[cfg(all(target_arch = \"x86_64\", target_feature = \"" TARGET_SSSE3 "\"))]\n"
             "let (head, rest) = {\n");
    emit(        "use core::arch::x86_64::*;\n"
                 "use core::mem::transmute;\n"
                 "// A high bit in a shuffle index selects zero.\n"
                 "const MASKS: [[u8; 16]; 3] = [\n"
                     "[128; 16],\n"
                     "[0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15],\n"
                     "[128; 16],\n"
                 "];\n"
                 "// SAFETY: SSSE3 is enabled. With tail in 1..=15 both 16-byte\n"
                 "// loads fit in MASKS. All u128 and __m128i bit patterns are valid.\n"
                 "unsafe {\n"
                     "let p = MASKS.as_ptr().cast::<u8>();\n"
                     "let first = _mm_loadu_si128(p.add(%s).cast());\n"
                     "let mask = _mm_loadu_si128(p.add(%s).cast());\n"
                     "let a = transmute::<u128, __m128i>(x);\n"
                     "let last = transmute::<u128, __m128i>(last);\n"
                     "let head = _mm_shuffle_epi8(a, first);\n"
                     "let end = _mm_shuffle_epi8(a, mask);\n"
                     "let keep = _mm_cmpgt_epi8(_mm_setzero_si128(), mask);\n"
                     "let rest = _mm_or_si128(end, _mm_and_si128(last, keep));\n"
                     "(\n"
                         "\ttransmute::<__m128i, u128>(head),\n"
                         "\ttransmute::<__m128i, u128>(rest),\n"
                     ")\n"
                 "}\n"
             "%s", little ? "tail" : "32 - tail", little ? "16 + tail" : "16 - tail",
             detect ? "}\n_ => {\n" :
             "};\n"
             "#[cfg(not(all(target_arch = \"x86_64\", target_feature = \"" TARGET_SSSE3 "\")))]\n"
             "let (head, rest) = {\n");
    emit(        "let bits = tail * 8;\n"
                 "let head = x %s (128 - bits);\n"
                 "let rest = (x %s bits) | (last & (u128::MAX %s (128 - bits)));\n"
                 "(head, rest)\n"
             "%s};\n"
             "x = advance(head, K128) ^ rest;\n"
         "}\n\n", little ? "<<" : ">>", little ? ">>" : "<<", little ? "<<" : ">>",
         detect ? "}\n" : "");
}

static void emit_rust_block_start(const struct gen *g, bool little, bool fixed)
{
    /*
     * With two callers rustc 1.93 outlines PMULL and inlines the NEON loop,
     * charging even short updates for the scratch frame and a function call.
     * Keep neon_fold separate and inline PMULL into both paths on ARM64.
     */
    emit(RUST_CLMUL);
    if (g->neon.cutoff) emit("#[cfg_attr(target_arch = \"aarch64\", inline(always))]\n");
    emit("fn update_blocks(c: u64, data: &[u8]) -> (u64, &[u8]) {\n");
    if (!fixed) emit_rust_block(little);
}

/* split_at avoids division for non-power-of-two groups. */
static void emit_rust_fold_loop(unsigned int count, bool arm_only)
{
    unsigned int bytes = CLMUL_BLOCK_BYTES * count;
    bool power_of_two = (count & (count - 1)) == 0;

    if (power_of_two) {
        emit("let mut groups = tail.chunks_exact(%u);\n"
             "for group in &mut groups {\n", bytes);
    } else {
        emit("while tail.len() >= %u {\n"
                 "let (group, rest) = tail.split_at(%u);\n"
                 "tail = rest;\n", bytes, bytes);
    }
    emit(    "for (lane, bytes) in %s.iter_mut().zip(group.chunks_exact(16)) {\n"
                 "let folded = advance(*lane, K%u);\n"
                 "let input = block(bytes);\n", arm_only ? "wide" : "lanes", 8 * bytes);
    if (!arm_only) {
        emit(    "#[cfg(target_arch = \"x86_64\")]\n"
                 "{\n"
                     "*lane = folded ^ input;\n"
                 "}\n"
                 "#[cfg(target_arch = \"aarch64\")]\n"
                 "{\n");
    }
    emit(            "// Keep the accumulators in vector registers between PMULLs.\n"
                     "use core::arch::aarch64::{uint64x2_t, veorq_u64};\n"
                     "use core::mem::transmute;\n"
                     "// SAFETY: NEON is enabled. Both types accept all 128-bit patterns.\n"
                     "unsafe {\n"
                         "let a = transmute::<u128, uint64x2_t>(folded);\n"
                         "let b = transmute::<u128, uint64x2_t>(input);\n"
                         "*lane = transmute::<uint64x2_t, u128>(veorq_u64(a, b));\n"
                     "}\n");
    if (!arm_only) emit("}\n");
    emit(    "}\n"
         "}\n\n");
    if (power_of_two && count > 1) emit("let tail = groups.remainder();\n");
}

static void emit_rust_long_fold(const struct gen *g)
{
    unsigned int b = g->tune.lanes;
    unsigned int lanes = g->tune.arm_lanes;
    unsigned int extra = CLMUL_BLOCK_BYTES * (lanes - b);
    unsigned int bits = 8 * CLMUL_BLOCK_BYTES * lanes;

    emit("#[cfg(target_arch = \"aarch64\")]\n"
         "let tail = if data.len() >= %u {\n"
             "const K%u: u128 = %s;\n"
             "let mut wide = [0u128; %u];\n"
             "wide[..%u].copy_from_slice(&lanes);\n"
             "let (first, %stail) = tail.split_at(%u);\n"
             "for (lane, bytes) in wide[%u..].iter_mut().zip(first.chunks_exact(16)) {\n"
                 "*lane = block(bytes);\n"
             "}\n", g->tune.arm_min, bits, clmul_constants(g, bits), lanes, b,
         (lanes & (lanes - 1)) ? "mut " : "", extra, b);
    emit_rust_fold_loop(lanes, true);
    emit_clmul_narrow(g);
    emit(    "tail\n"
         "} else {\n"
             "tail\n"
         "};\n");
}

static void emit_rust_clmul(const struct gen *g)
{
    unsigned int b = g->tune.lanes;
    struct reduction r = clmul_reduction(&g->m);
    bool ref = g->m.refin;
    bool reverse_last = clmul_reverse_last(&g->m);
    bool little = ref || reverse_last;
    bool fixed = has_fixed_blocks(g);
    bool shared = combine_clmul(g) || has_fixed_clmul(g) || g->max_vector_bits == 512;

    /* Dispatch, combine and fixed-size kernels share module-level helpers. */
    if (fixed) emit_rust_block_helper(little, !g->detect);
    if (!shared && !g->detect) emit_rust_block_start(g, little, false);
    emit(g->detect ? "#[cfg(target_arch = \"x86_64\")]\n#[inline(always)]\n" :
         "#[cfg(all(\n" RUST_X86("\t") "))]\n#[inline]\n");
    emit(    "fn mul<const SELECT: i32>(x: u128, k: u128) -> u128 {\n"
                 "use core::arch::x86_64::*;\n"
                 "// SAFETY: %s requires both SSE2 and PCLMULQDQ.\n"
                 "// Both types hold 128 bits with no padding or invalid bit patterns.\n"
                 "unsafe {\n"
                     "let a = core::mem::transmute::<u128, __m128i>(x);\n"
                     "let b = core::mem::transmute::<u128, __m128i>(k);\n"
                     "core::mem::transmute::<__m128i, u128>(_mm_clmulepi64_si128::<SELECT>(a, b))\n"
                 "}\n"
             "}\n\n"
             "%s", g->detect ? "dispatch" : "cfg above",
             g->detect ? "#[cfg(target_arch = \"aarch64\")]\n#[inline(always)]\n" :
             "#[cfg(all(\n" RUST_ARM("\t") "))]\n#[inline]\n");
    emit(    "fn mul<const SELECT: i32>(x: u128, k: u128) -> u128 {\n"
                 "use core::arch::aarch64::vmull_p64;\n"
                 "// SAFETY: %s requires NEON and AES (including PMULL).\n"
                 "let a = (x >> ((SELECT & 1) * 64)) as u64;\n"
                 "let b = (k >> ((SELECT >> 4) * 64)) as u64;\n"
                 "unsafe { vmull_p64(a, b) }\n"
             "}\n\n", g->detect ? "dispatch" : "cfg above");
    if (shared && !g->detect) emit(RUST_CLMUL);
    emit(    "#[inline]\n"
             "fn advance(x: u128, k: u128) -> u128 {\n"
                 "mul::<0x00>(x, k) ^ mul::<0x11>(x, k)\n"
             "}\n\n");
    if (fixed) {
        if (!g->detect) emit(RUST_CLMUL);
        emit("#[inline]\n"
             "fn reduce(x: u128, single_word: bool) -> u64 {\n"
                 "reduce_seed(x, single_word, 0)\n"
             "}\n\n");
    }
    if (shared && !g->detect) emit(RUST_CLMUL);
    emit(    "// Barrett reduction. A single word needs only one reciprocal product.\n"
             "#[inline]\n"
             "fn %s(x: u128, single_word: bool%s) -> u64 {\n"
                 "const INV: u128 = 0x%016" PRIx64 "%016" PRIx64 ";\n"
                 "const POLY: u128 = 0x%016" PRIx64 ";\n", fixed ? "reduce_seed" : "reduce",
             fixed ? ", seed: u128" : "", r.hi, r.lo, r.poly);
    if (ref) {
        emit(    "let mut q = mul::<0x01>(x, INV);\n"
                 "if !single_word {\n"
                     "q ^= mul::<0x10>(x, INV) ^ (mul::<0x00>(x, INV) >> 64);\n"
                 "}\n");
    } else {
        emit(    "let mut cross = mul::<0x10>(x, INV);\n"
                 "let mut q = x;\n"
                 "if !single_word {\n"
                     "cross ^= mul::<0x01>(x, INV);\n"
                     "q ^= mul::<0x11>(x, INV);\n"
                 "}\n"
                 "q ^= cross >> 64;\n");
    }
    if (fixed) emit("q ^= seed;\n");
    if (ref) emit("(mul::<0x00>(q, POLY) >> 64) as u64%s\n", r.top ? " ^ q as u64" : "");
    else emit("mul::<0x00>(q, POLY) as u64\n");
    emit(    "}\n\n");
    if (g->detect) {
        emit("#[inline(always)]\n"
             "fn blocks<const SHUFFLE: bool>(c: u64, data: &[u8]) -> (u64, &[u8]) {\n");
        if (!fixed) emit_rust_block(little);
    } else if (shared) {
        emit_rust_block_start(g, little, fixed);
    }
    emit(    "let n = data.len();\n"
             "if n < 16 {\n"
                 "if n > 8 {\n"
                     "// Keep the prefix from the first load and the full last word.\n"
                     "let bits = (n - 8) * 8;\n"
                     "let first = u64::from_%s_bytes(data[..8].try_into().unwrap()) ^ c;\n"
                     "let last = u64::from_%s_bytes(data[n - 8..].try_into().unwrap()) ^ (c %s bits);\n"
                     "let first = first %s (64 - bits);\n"
                     "let x = ((%s as u128) << 64) | %s as u128;\n"
                     "return (reduce(x, false), &[]);\n"
                 "}\n", ref ? "le" : "be", ref ? "le" : "be", ref ? ">>" : "<<",
             ref ? "<<" : ">>", ref ? "last" : "first", ref ? "first" : "last");
    emit(        "// Merge overlapping loads into one zero-padded word.\n"
                 "let pad = (8 - n) * 8;\n"
                 "let first = u32::from_%s_bytes(data[..4].try_into().unwrap()) as u64;\n"
                 "let last = u32::from_%s_bytes(data[n - 4..].try_into().unwrap()) as u64;\n"
                 "let word = %s;\n"
                 "let word = (word ^ (c %s pad)) as u128;\n",
                 ref ? "le" : "be", ref ? "le" : "be",
                 ref ? "(first << pad) | (last << 32)" : "(first << (32 - pad)) | last", ref ? "<<" : ">>");
    if (g->tbits > 32) {
        emit(    "// Keep the part of the CRC that extends past the input.\n"
                 "let rest = (c %s 32) %s (32 - pad);\n", ref ? ">>" : "<<", ref ? ">>" : "<<");
    }
    emit(        "return (reduce(%s, true)%s, &[]);\n"
             "}\n\n", ref ? "word << 64" : "word", g->tbits > 32 ? " ^ rest" : "");
    if (reverse_last) {
        emit("// These constants shift whole bytes. Reverse only before reduction.\n");
    }
    emit_clmul_constants(g);
    emit(    "let seed = %s;\n", reverse_last ? "(c >> 56) as u128" :
             ref ? "c as u128" : "(c as u128) << 64");
    if (b > 1) {
        emit("let mut x = if data.len() < %u {\n"
                 "let mut x = seed ^ block(&data[..16]);\n"
                 "for bytes in data[16..].chunks_exact(16) {\n"
                     "x = advance(x, K128) ^ block(bytes);\n"
                 "}\n"
                 "x\n"
             "} else {\n", CLMUL_BLOCK_BYTES * b);
    }
    /* chunks_exact avoids division when the group size is a power of two. */
    bool power_of_two = (b & (b - 1)) == 0;
    emit(        "let (first, %stail) = data.split_at(%u);\n"
                 "let mut lanes = [0u128; %u];\n"
                 "lanes[0] = seed;\n"
                 "for (lane, bytes) in lanes.iter_mut().zip(first.chunks_exact(16)) {\n"
                     "*lane ^= block(bytes);\n"
                 "}\n", power_of_two ? "" : "mut ", CLMUL_BLOCK_BYTES * b, b);
    if (g->tune.arm_lanes) emit_rust_long_fold(g);
    emit_rust_fold_loop(b, false);
    emit_clmul_remainder(g, NULL);
    emit_clmul_merge(g);
    emit(b > 1 ? "lanes[0]\n};\n" : "let mut x = lanes[0];\n");
    emit_rust_clmul_tail(little, g->detect);
    if (reverse_last) emit("let x = x.swap_bytes();\n");
    emit(    "(reduce(x, false), &[])\n"
         "}\n");
    if (!g->detect) emit("\n");
}

/* Convert between the public register and the 64-bit CLMUL register. */
static const char *rust_expand_crc(const struct gen *g)
{
    if (g->tbits == 64) return "crc";
    return g->m.refin ? "crc as u64" : str("(crc as u64) << %u", 64 - g->tbits);
}

static const char *rust_extract_crc(const struct gen *g)
{
    if (g->tbits == 64) return "c";
    return g->m.refin ? str("c as ${type}") : str("(c >> %u) as ${type}", 64 - g->tbits);
}

static void emit_rust_fixed_short(const struct gen *g, const struct fixed_plan *p)
{
    const struct short_reduction *s = &p->short_crc;
    const char *order = g->m.refin ? "le" : "be";
    emit("let c = %s;\n"
         "// Keep only the prefix of the first load and include the entire CRC.\n"
         "let first = u64::from_%s_bytes(data[..8].try_into().unwrap());\n"
         "let last = u64::from_%s_bytes(data[%u..].try_into().unwrap());\n"
         "let a = (first & %s) ^ c;\n"
         "// One reciprocal product per input word, then one for the remainder.\n"
         "let q = mul::<0x00>(a as u128, %s);\n"
         "let q = q ^ mul::<0x00>(last as u128, %s);\n",
         rust_expand_crc(g), order, order, p->size - 8, hex(s->mask, 16),
         hex(s->first, 16), hex(s->last, 16));
    /* Keep the quotient in the high lane to avoid a scalar round trip on rustc 1.93. */
    if (!g->m.refin) emit("let q = q ^ ((last as u128) << 64);\n");
    emit(g->m.refin ? "let c = (mul::<0x00>(q, %s) >> 64) as u64;\n" :
                      "let c = mul::<0x01>(q, %s) as u64;\n", hex(s->poly, 16));
    emit("%s\n", rust_extract_crc(g));
}

/* Exact-size kernels use the same CLMUL helpers as update, without its loops. */
static void emit_rust_fixed_body(const struct gen *g, const struct fixed_plan *p)
{
    if (!p->blocks) {
        emit_rust_fixed_short(g, p);
        return;
    }
    bool reverse = clmul_reverse_last(&g->m);
    emit("let c = %s;\n"
         "// Include the incoming state in the final quotient.\n", rust_expand_crc(g));
    if (g->m.refin || g->tbits > 32) {
        emit("let seed = mul::<0x00>(c as u128, %s);\n", hex(p->seed.hi, 16));
    }
    if (!g->m.refin || g->tbits > 32) {
        const char *term = str("mul::<0x00>(c as u128, %s) >> 64", hex(p->seed.lo, 16));
        emit("let seed = %s;\n", g->tbits > 32 ? str("seed ^ (%s)", term) : term);
    }

    if (p->blocks > p->lanes) {
        emit("const STRIDE: u128 = %s;\n", clmul_constants(g, p->lanes * 128));
    }
    for (unsigned int i = 0; i < p->blocks; i++) {
        unsigned int lane = i % p->lanes;
        if (i < p->lanes) {
            emit("let a%u = block(&data[%u..%u]);\n", lane, 16 * i, 16 * i + 16);
        } else {
            emit("let a%u = advance(a%u, STRIDE) ^ block(&data[%u..%u]);\n",
                 lane, lane, 16 * i, 16 * i + 16);
        }
    }
    const char *sum = "a0";
    for (unsigned int i = 0; i < p->lanes; i++) {
        if (p->advance[i]) {
            emit("let a%u = advance(a%u, %s);\n", i, i, clmul_constants(g, p->advance[i]));
        }
        if (i) sum = str("%s ^ a%u", sum, i);
    }
    if (p->tail) {
        emit("// Keep only the new bytes in the last, overlapping load.\n"
             "let tail = block(&data[%u..]) & 0x%016" PRIx64 "%016" PRIx64 ";\n",
             p->size - 16, p->mask.hi, p->mask.lo);
        sum = str("%s ^ tail", sum);
    }
    emit("let x = %s;\n", sum);
    if (reverse) emit("let x = x.swap_bytes();\n");
    emit("let c = reduce_seed(x, false, seed);\n"
         "%s\n", rust_extract_crc(g));
}

/* Called inside the dispatch module, sharing its feature cache and safety checks. */
static void emit_rust_fixed_dispatch(const struct gen *g)
{
    emit(RUST_PORTABLE
         "fn fixed_portable(crc: ${type}, data: &[u8]) -> ${type} {\n"
             "let (c, rest) = super::portable(%s, data);\n"
             "let mut crc = %s;\n"
             "for &byte in rest {\n"
                 "crc = next(crc, byte);\n"
             "}\n"
             "crc\n"
         "}\n", rust_expand_crc(g), rust_extract_crc(g));
    for (unsigned int i = 0; i < g->fixed.count; i++) {
        unsigned int size = g->fixed.sizes[i];
        if (!fixed_clmul(g, size)) continue;
        struct fixed_plan p = plan_fixed(g, size);
        bool shuffle = p.blocks && !g->m.refin;
        const char *target = x86_targets(shuffle ? X86_SHUFFLE : X86_BASIC, true);
        emit("\n#[inline]\n"
             "pub(super) fn fixed_%u(crc: ${type}, data: &[u8; %u]) -> ${type} {\n"
                 "#[cfg_attr(target_arch = \"x86_64\", target_feature(enable = \"%s\"))]\n"
                 "#[cfg_attr(target_arch = \"aarch64\", target_feature(enable = \"" TARGET_AES "\"))]\n"
                 "unsafe fn fast(crc: ${type}, data: &[u8; %u]) -> ${type} {\n", size, size, target, size);
        emit_rust_fixed_body(g, &p);
        emit(    "}\n");
        if (shuffle || arm_crc32(g)) {
            emit("#[cfg(target_arch = \"x86_64\")]\n"
                 "const NEEDED: u8 = REQUIRED%s;\n"
                 "#[cfg(target_arch = \"aarch64\")]\n"
                 "const NEEDED: u8 = REQUIRED%s;\n"
                 "let bits = if KNOWN & NEEDED == NEEDED {\n"
                     "KNOWN\n"
                 "} else {\n"
                     "features()\n"
                 "};\n", shuffle ? str(" | CPU_%s", x86_features[X86_SHUFFLE].name) : "",
                 arm_crc32(g) ? " | CPU_CRC32" : "");
            emit_arm_dispatch(g, size);
        }
        emit(    RUST_PORTABLE
                 "if %s & REQUIRED == 0 {\n"
                     "return fixed_portable(crc, data);\n"
                 "}\n", shuffle || arm_crc32(g) ? "bits" : "features()");
        if (shuffle || arm_crc32(g)) emit("debug_assert_ne!(bits & REQUIRED, 0);\n");
        if (shuffle) {
            emit("#[cfg(target_arch = \"x86_64\")]\n"
                 "if bits & CPU_%s == 0 {\n"
                     "// SAFETY: PCLMULQDQ is available. basic consumes all inputs >= 16 bytes.\n"
                     "let (c, rest) = unsafe { basic(%s, data) };\n"
                     "debug_assert!(rest.is_empty());\n"
                     "return %s;\n"
                 "}\n", x86_features[X86_SHUFFLE].name, rust_expand_crc(g), rust_extract_crc(g));
        }
        emit(    "// SAFETY: the target or CpuDetect guarantees the required features.\n"
                 "unsafe { fast(crc, data) }\n"
             "}\n");
    }
}

void emit_rust_fixed(const struct gen *g, const struct fixed_plan *p)
{
    if (g->detect) {
        emit("\n#[cfg(" RUST_TARGET ")]\n"
             "use self::dispatch::fixed_%u;\n"
             "#[cfg(not(" RUST_TARGET "))]\n", p->size);
    } else {
        emit("\n" RUST_CLMUL
             "#[inline]\n"
             "fn fixed_%u(crc: ${type}, data: &[u8; %u]) -> ${type} {\n", p->size, p->size);
        emit_arm_dispatch(g, p->size);
        emit_rust_fixed_body(g, p);
        emit("}\n"
             RUST_NO_CLMUL);
    }
    emit("#[inline]\n"
         "fn fixed_%u(crc: ${type}, data: &[u8; %u]) -> ${type} {\n"
             "update(crc, data)\n"
         "}\n", p->size, p->size);
}

void emit_rust_x86_cfg(enum x86_variant last)
{
    emit("#[cfg(all(\n"
         "\ttarget_arch = \"x86_64\",\n"
         "\ttarget_feature = \"sse2\"");
    for (unsigned int i = X86_BASIC; i <= last; i++) {
        emit(",\n\ttarget_feature = \"%s\"", x86_features[i].rust_target);
    }
    emit("\n))]\n");
}

static void emit_rust_masks(const char *arch, const struct cpu_feature *features, unsigned int count)
{
    const char *cfg = str("#[cfg(target_arch = \"%s\")]\n", arch);

    emit("%sconst REQUIRED: u8 = CPU_%s;\n"
         "%sconst USEFUL: u8 = ", cfg, features[0].name, cfg);
    for (unsigned int i = 0; i < count; i++) {
        emit("%sCPU_%s", i ? " | " : "", features[i].name);
    }
    emit(";\n%sconst KNOWN: u8 = ", cfg);
    for (unsigned int i = 0; i < count; i++) {
        emit("%s%scfg!(target_feature = \"%s\") as u8 * CPU_%s%s",
             i ? "\n\t| " : "", count > 1 ? "(" : "", features[i].rust_target,
             features[i].name, count > 1 ? ")" : "");
    }
    emit(";\n\n");
}

static void emit_rust_x86_return(const struct gen *g, const char *function)
{
    if (g->detect) {
        emit("return (%s(c, data), &[]);\n", function);
    } else {
        emit("let c = %s(c, data);\n"
             "return %s;\n", function, rust_extract_crc(g));
    }
}

static void emit_rust_avx2_dispatch(const struct gen *g)
{
    if (g->fold.kind == FOLD_NONE) return;
    if (!g->detect) emit_rust_x86_cfg(X86_XOR_FOLD);
    emit("if %sdata.len() >= %u {\n", g->detect ? "bits & CPU_AVX2 != 0 && " : "", g->fold.cutoff);
    emit_rust_x86_return(g, "xor_fold");
    emit("}\n");
}

static void emit_rust_x86_update(const struct gen *g)
{
    if (!g->wide_first) emit_rust_avx2_dispatch(g);
    if (g->max_vector_bits == 512) {
        if (g->detect) {
            emit("const WIDE: u8 = CPU_AVX2 | CPU_VPCLMULQDQ | CPU_AVX512BW;\n"
                 "if data.len() >= %u && bits & WIDE == WIDE {\n", WIDE_BYTES);
        } else {
            emit_rust_x86_cfg(X86_WIDE);
            emit("if data.len() >= %u {\n", WIDE_BYTES);
        }
        if (g->wide_fold.cutoff) {
            emit("if data.len() >= %u {\n", g->wide_fold.cutoff);
            emit_rust_x86_return(g, "wide_xor");
            emit("}\n");
            if (g->wide_fold.sparse) {
                emit("if data.len() >= %u {\n", g->fold.cutoff);
                emit_rust_x86_return(g, "xor_fold");
                emit("}\n");
            }
        }
        emit_rust_x86_return(g, "wide");
        emit("}\n");
    }
    if (g->wide_first) emit_rust_avx2_dispatch(g);
}

static void emit_rust_dispatch(const struct gen *g)
{
    bool fold = g->fold.kind != FOLD_NONE;
    bool combine = combine_clmul(g);

    emit("/// CPU features usable by all callers of this module.\n"
         "pub struct Cpu;\n\n"
         "/// Implement for Cpu in the crate containing this module.\n"
         "///\n"
         "/// Bit assignments are stable across versions. This module ignores unknown\n"
         "/// bits, so a shared detector can also report flags from newer versions.\n"
         "///\n"
         "/// # Safety\n"
         "/// Each reported feature known to this module must guarantee the full Rust\n"
         "/// target feature, including its prerequisites and register state, for every\n"
         "/// calling thread throughout the life of the program.\n"
         "/// The hook can run concurrently. Do not call back into this module.\n"
         "pub unsafe trait CpuDetect {\n"
             "/// Return the same mask on every call, or zero if unsure.\n"
             "fn cpu_detect() -> u8;\n"
         "}\n\n"
         "const _: fn() -> u8 = <Cpu as CpuDetect>::cpu_detect;\n\n");
    for (unsigned int i = X86_BASIC; i <= X86_WIDE; i++) {
        const struct cpu_feature *f = &x86_features[i];
        emit("/// x86-64 %s\n"
             "#[allow(dead_code)]\n"
             "pub const CPU_%s: u8 = %u;\n", f->rust_target, f->name, f->bit);
    }
    for (unsigned int i = ARM_PMULL; i <= ARM_CRC32; i++) {
        const struct cpu_feature *f = &arm_features[i];
        emit("/// AArch64 %s (%s)\n"
             "#[allow(dead_code)]\n"
             "pub const CPU_%s: u8 = %u;\n", f->rust_target,
             i == ARM_PMULL ? "both AES and PMULL" : "CRC32 and CRC32C", f->name, f->bit);
    }
    emit("\n");

    emit("#[cfg(" RUST_TARGET ")]\n"
         "use self::dispatch::%s;\n"
         "#[cfg(not(" RUST_TARGET "))]\n"
         "use self::%s;\n", combine ? "{advance_crc, update_blocks}" : "update_blocks",
         combine ? "{advance_soft as advance_crc, portable as update_blocks}" :
                   "portable as update_blocks");
    emit("\n#[cfg(" RUST_TARGET ")]\n"
         "mod dispatch {\n"
             "use super::*;\n\n");
    emit_rust_masks("x86_64", x86_features, x86_max_variant(g) + 1);
    emit_rust_masks("aarch64", arm_features, arm_crc32(g) ? 2 : 1);
    if (arm_crc32(g)) emit_arm_crc(g);

    emit(    "#[inline]\n"
             "fn features() -> u8 {\n"
                 "if KNOWN == USEFUL {\n"
                     "return KNOWN;\n"
                 "}\n"
                 "#[cfg(not(target_has_atomic = \"8\"))]\n"
                 "{\n"
                     "KNOWN\n"
                 "}\n"
                 "#[cfg(target_has_atomic = \"8\")]\n"
                 "{\n"
                     "use core::sync::atomic::{AtomicU8, Ordering::Relaxed};\n"
                     "static CACHE: AtomicU8 = AtomicU8::new(0);\n\n"
                     "// The byte is the entire shared state. Concurrent probes are OK.\n"
                     "#[cold]\n"
                     "#[inline(never)]\n"
                     "fn probe() -> u8 {\n"
                         "const READY: u8 = %u;\n"
                         "let bits = READY | KNOWN | (<Cpu as CpuDetect>::cpu_detect() & USEFUL);\n"
                         "CACHE.store(bits, Relaxed);\n"
                         "bits\n"
                     "}\n\n"
                     "match CACHE.load(Relaxed) {\n"
                         "0 => probe(),\n"
                         "bits => bits,\n"
                     "}\n"
                 "}\n"
             "}\n\n"
             "#[inline]\n"
             "pub(super) fn update_blocks(c: u64, data: &[u8]) -> (u64, &[u8]) {\n"
                 "let bits = features();\n", CPU_READY);
    emit_arm_dispatch(g, 0);
    emit(        RUST_PORTABLE
                 "if bits & REQUIRED == 0 {\n"
                     "return super::portable(c, data);\n"
                 "}\n"
                 "debug_assert_ne!(bits & REQUIRED, 0);\n"
                 "// SAFETY: the target or CpuDetect guarantees each selected feature.\n"
                 "unsafe {\n"
                     "#[cfg(target_arch = \"x86_64\")]\n"
                     "if bits & CPU_%s != 0 {\n", x86_features[X86_SHUFFLE].name);
    emit_rust_x86_update(g);
    emit(                "return shuffle(c, data);\n"
                     "}\n");
    if (g->neon.cutoff) {
        emit(        "#[cfg(target_arch = \"aarch64\")]\n"
                     "if data.len() >= %u {\n"
                         "return (neon_fold(c, data), &[]);\n"
                     "}\n", g->neon.cutoff);
    }
    emit(            "basic(c, data)\n"
                 "}\n"
             "}\n\n"
             RUST_MUL_TARGET
             "unsafe fn basic(c: u64, data: &[u8]) -> (u64, &[u8]) {\n"
                 "blocks::<false>(c, data)\n"
             "}\n\n"
             "#[cfg(target_arch = \"x86_64\")]\n"
             "#[target_feature(enable = \"%s\")]\n"
             "unsafe fn shuffle(c: u64, data: &[u8]) -> (u64, &[u8]) {\n"
                 "blocks::<true>(c, data)\n"
             "}\n\n", x86_targets(X86_SHUFFLE, true));

    emit_rust_clmul(g);
    if (g->max_vector_bits == 512) emit_wide(g);
    if (has_fixed_clmul(g)) {
        emit("\n");
        emit_rust_fixed_dispatch(g);
    }
    emit_neon_fold(g);
    if (fold) {
        emit("\n");
        emit_xor_fold(g);
    }
    if (combine) {
        emit("\n#[inline]\n"
             "pub(super) fn advance_crc(crc: ${type}, len: u64) -> ${type} {\n"
                 "if len == 0 {\n"
                     "return crc;\n"
                 "}\n"
                 RUST_PORTABLE
                 "if features() & REQUIRED == 0 {\n"
                     "return super::advance_soft(crc, len);\n"
                 "}\n"
                 "// SAFETY: the target or CpuDetect guarantees carry-less multiply.\n"
                 "unsafe { advance_fast(crc, len) }\n"
             "}\n\n");
        emit_combine_clmul(g);
    }
    emit("}\n\n");
}

static void emit_rust_update(const struct gen *g)
{
    bool wide = g->algo == ALGO_INTERLEAVED || uses_clmul(g);
    bool right = g->m.refin;
    const char *endian = right ? "le" : "be";
    unsigned int t = g->tbits;

    bool clmul = uses_clmul(g);

    if (clmul) {
        if (g->detect) {
            emit_rust_dispatch(g);
            emit(RUST_PORTABLE
                 "fn portable(mut c: u64, data: &[u8]) -> (u64, &[u8]) {\n");
        } else {
            if (arm_crc32(g)) emit_arm_crc(g);
            emit_rust_clmul(g);
            if (g->max_vector_bits == 512) emit_wide(g);
            emit_xor_fold(g);
            emit_neon_fold(g);
            emit(RUST_NO_CLMUL
                 "fn update_blocks(mut c: u64, data: &[u8]) -> (u64, &[u8]) {\n");
        }
    }
    if (wide) {
        emit("#[inline]\n"
             "fn load(bytes: &[u8]) -> u64 {\n"
                 "u64::from_%s_bytes(bytes.try_into().unwrap())\n"
             "}\n\n", endian);
        emit_rust_word(g, 8, 0);
        if (g->interleave > 1) emit_rust_word(g, 8, 8);
        if (clmul) {
            emit_rust_interleaved(g);
            emit(    "(c, words.remainder())\n"
                 "}\n\n");
        }
    } else if (g->algo == ALGO_WORD) {
        emit_rust_word(g, 4, 0);
    }
    if (g->algo == ALGO_XOR_SHIFT) {
        emit_shift_bulk(g);
        emit("/// Add a slice to the running state.\n"
             "pub fn update(crc: ${type}, data: &[u8]) -> ${type} {\n");
        emit_shift_update(g);
        emit("}\n\n");
        return;
    }
    emit("/// Add a slice to the running state.\n"
         "pub fn update(mut crc: ${type}, data: &[u8]) -> ${type} {\n");
    if (!g->detect) emit_arm_dispatch(g, 0);
    if (wide) {
        if (clmul) {
            if (g->detect) {
                emit("let data = if data.len() >= %u {\n", CLMUL_MIN_BYTES);
            } else {
                emit("const MIN_BLOCK: usize = if cfg!(" RUST_FEATURES ") {\n"
                         "%u\n"
                     "} else {\n"
                         "8\n"
                     "};\n"
                     "let data = if data.len() >= MIN_BLOCK {\n", CLMUL_MIN_BYTES);
            }
        }
        emit(        "let %sc = %s;\n", clmul ? "" : "mut ", rust_expand_crc(g));
        if (clmul) {
            if (!g->detect) emit_rust_x86_update(g);
            if (!g->detect && g->neon.cutoff) {
                emit(    "#[cfg(all(\n\ttarget_endian = \"little\",\n" RUST_ARM("\t") "))]\n"
                         "if data.len() >= %u {\n"
                             "let c = neon_fold(c, data);\n"
                             "return %s;\n"
                         "}\n", g->neon.cutoff, rust_extract_crc(g));
            }
            emit(    "let (c, rest) = update_blocks(c, data);\n");
        } else {
            emit_rust_interleaved(g);
        }
        emit(        "crc = %s;\n", rust_extract_crc(g));
        if (clmul) {
            emit(    "rest\n"
                 "} else {\n"
                     "data\n"
                 "};\n");
        }
    } else if (g->algo == ALGO_WORD) {
        emit("let mut words = data.chunks_exact(4);\n"
             "for bytes in &mut words {\n"
                 "let x = u32::from_%s_bytes(bytes.try_into().unwrap());\n", endian);
        if (t == 64) {
            emit("crc = (crc %s 32) ^ word(x ^ %s);\n", right ? ">>" : "<<",
                 right ? "crc as u32" : "(crc >> 32) as u32");
        } else {
            emit("crc = word(x ^ %s);\n", t == 32 ? "crc" :
                 right ? "crc as u32" : str("((crc as u32) << %u)", 32 - t));
        }
        emit("}\n");
    }
    emit(    "for &byte in %s {\n"
                 "crc = next(crc, byte);\n"
             "}\n"
             "crc\n"
         "}\n\n", (wide && !clmul) || g->algo == ALGO_WORD ? "words.remainder()" : "data");
}

void emit_rust(const struct gen *g)
{
    const struct model *m = &g->m;
    const char *result = m->refin != m->refout ? "crc.reverse_bits()" : "crc";

    emit_header_comment(g);
    if (table_size(g)) {
        unsigned int parts = table_layout(g).parts;
        emit_table_parts(g, 0, uses_clmul(g) ? 1 : parts > 8 ? 8 : parts);
        emit("\n");
    }
    emit("/// Start a new calculation.\n"
         "#[inline]\n"
         "pub const fn init() -> ${type} {\n"
             "%s\n"
         "}\n\n", rconst(g, init_register(g)));
    if (g->algo == ALGO_XOR_SHIFT) emit_shift_reducer(g);
    emit_rust_next(g);
    emit_rust_update(g);
    if (g->shift && !m->refout) {
        result = str(m->xorout ? "(%s >> %u)" : "%s >> %u", result, g->shift);
    }
    if (m->xorout) {
        result = str("%s ^ %s", result, rconst(g, m->xorout));
    }
    emit("/// Convert the running state to a CRC.\n"
         "#[inline]\n"
         "pub const fn finalize(crc: ${type}) -> ${type} {\n"
             "%s\n"
         "}\n\n"
         "/// Calculate the CRC of a complete slice.\n", result);
    /* A private module may use only the fixed-size functions. */
    if (g->fixed.count) emit("#[allow(dead_code)]\n");
    emit("#[inline]\n"
         "pub fn calc(data: &[u8]) -> ${type} {\n"
             "finalize(update(init(), data))\n"
         "}\n");
    emit_fixed_rust(g);
    if (g->combine) emit_combine(g);
    if (g->test) {
        emit("\n#[cfg(test)]\n"
             "mod tests {\n"
                 "use super::*;\n\n");
        emit_test_vectors(g);
        emit_fold_test(g);
        emit_fixed_test(g);
        emit(    "#[test]\n"
                 "fn reference_vectors() {\n"
                     "assert_eq!(calc(b\"123456789\"), %s);\n"
                     "for (offset, row) in EXPECTED.iter().enumerate() {\n"
                         "for (len, &want) in row.iter().enumerate() {\n"
                             "let data = &DATA[offset..offset + len];\n"
                             "assert_eq!(calc(data), want, \"offset {offset}, len {len}\");\n"
                             "assert_eq!(finalize(data.iter().copied().fold(init(), next)), want);\n"
                             "for cut in 0..=len {\n"
                                 "let (a, b) = data.split_at(cut);\n"
                                 "let state = update(init(), a);\n"
                                 "assert_eq!(finalize(update(state, b)), want, \"cut {cut}, len {len}\");\n"
                             "}\n", hex(crc_check(m), (m->width + 3) / 4));
        if (g->combine) {
            emit(            "let (a, b) = data.split_at(len / 2);\n"
                             "assert_eq!(combine(calc(a), calc(b), b.len() as u64), want);\n");
        }
        emit(        "}\n"
                     "}\n"
                 "}\n"
             "}\n");
    }
}
