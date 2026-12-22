// Each invocation starts with empty caches. Restrict probes to real host features.
#![no_std]

include!("available.rs");

pub mod crc;
mod plain;
pub use plain::calc;
detector!(plain);

#[cfg(not(test))]
unsafe impl crc::CpuDetect for crc::Cpu {
    fn cpu_detect() -> u8 {
        0
    }
}

#[cfg(test)]
extern crate std;

#[cfg(test)]
use core::sync::atomic::{AtomicUsize, Ordering::Relaxed};

#[cfg(test)]
static CALLS: AtomicUsize = AtomicUsize::new(0);

#[cfg(test)]
static ROUTES: AtomicUsize = AtomicUsize::new(0);

#[cfg(test)]
fn mask() -> u8 {
    std::env::var("CRC_MASK").map_or(255, |s| s.parse().unwrap())
}

// Simulate an additional flag returned by a newer shared detector.
#[cfg(test)]
const FUTURE: u8 = 128;

#[cfg(test)]
// SAFETY: Known features are limited to those detected by the standard library.
unsafe impl crc::CpuDetect for crc::Cpu {
    fn cpu_detect() -> u8 {
        CALLS.fetch_add(1, Relaxed);
        (available!(crc) | FUTURE) & mask()
    }
}

// Run this test in isolation so that combine is the first potential probe.
#[test]
fn routes() {
    use crc::*;
    assert_eq!(
        [
            CPU_PCLMULQDQ,
            CPU_SSSE3,
            CPU_AVX2,
            CPU_AES_PMULL,
            CPU_CRC32,
            CPU_VPCLMULQDQ,
            CPU_AVX512BW
        ],
        [1, 2, 4, 8, 16, 32, 64]
    );
    let mut data = [0; 65537];
    for (i, b) in data.iter_mut().enumerate() {
        *b = (i ^ (i >> 7)) as u8;
    }
    for n in 0..4 {
        let _ = calc(&data[..n]);
    }
    assert_eq!(combine(123, 0, 0), 123);
    assert_eq!(CALLS.load(Relaxed), 0);
    assert_eq!(combine(0x9be3e0a3, 0x4dbdf21c, 1 << 63), 0x62dafcba);
    let wide = CPU_AVX2 | CPU_AVX512BW | CPU_VPCLMULQDQ;
    let known = (cfg!(target_feature = "pclmulqdq") as u8 * CPU_PCLMULQDQ)
        | (cfg!(target_feature = "ssse3") as u8 * CPU_SSSE3)
        | (cfg!(target_feature = "avx2") as u8 * CPU_AVX2)
        | (cfg!(target_feature = "vpclmulqdq") as u8 * CPU_VPCLMULQDQ)
        | (cfg!(target_feature = "avx512bw") as u8 * CPU_AVX512BW)
        | (cfg!(target_feature = "aes") as u8 * CPU_AES_PMULL)
        | (cfg!(target_feature = "crc") as u8 * CPU_CRC32);
    let (required, useful) = if cfg!(all(target_arch = "x86_64", target_feature = "sse2")) {
        (CPU_PCLMULQDQ, CPU_PCLMULQDQ | CPU_SSSE3 | wide)
    } else if cfg!(all(
        target_arch = "aarch64",
        target_endian = "little",
        target_feature = "neon"
    )) {
        (CPU_AES_PMULL, CPU_AES_PMULL | CPU_CRC32)
    } else {
        (0, 0)
    };
    assert_eq!(
        CALLS.load(Relaxed),
        usize::from(known & required != required)
    );
    let bits = (known | (available!(crc) & mask())) & useful;
    // The test driver instruments kernel entry, including the hybrid tail.
    let mut state = init();
    for len in 1..=data.len() - 1 {
        state = next(state, data[len]);
        if len <= 1344
            || (4095..=4097).contains(&len)
            || (24575..=24577).contains(&len)
            || len == 65536
        {
            let input = &data[1..=len];
            ROUTES.store(0, Relaxed);
            assert_eq!(calc(input), finalize(state));
            let expected = if len < 4 {
                0
            } else if bits & CPU_CRC32 != 0 {
                if len >= 960 && bits & CPU_AES_PMULL != 0 {
                    64 | 32
                } else {
                    32
                }
            } else if bits & required == 0 {
                1
            } else if bits & CPU_SSSE3 == 0 {
                2
            } else if len >= 24576 && bits & wide == wide {
                256 | 128
            } else if len >= 256 && bits & wide == wide {
                128
            } else if len >= 4096 && bits & CPU_AVX2 != 0 {
                4 | 8
            } else {
                4
            };
            assert_eq!(ROUTES.load(Relaxed), expected, "len {len}");
            let (a, b) = input.split_at(len / 3);
            assert_eq!(update(update(init(), a), b), state);
        }
    }
    let first = &data[1..61];
    let second = &data[61..4158];
    let expected = if bits & CPU_CRC32 != 0 {
        32
    } else if bits & required != 0 {
        16 // Fixed kernel
    } else {
        1 // Portable fallback
    };
    let short = calc(&first[..12]);
    ROUTES.store(0, Relaxed);
    assert_eq!(calc_12(first[..12].try_into().unwrap()), short);
    assert_eq!(ROUTES.load(Relaxed), expected);
    let checksum = calc(first);
    ROUTES.store(0, Relaxed);
    assert_eq!(calc_60(first.try_into().unwrap()), checksum);
    assert_eq!(ROUTES.load(Relaxed), expected);
    ROUTES.store(0, Relaxed);
    let running = update_60(init(), first.try_into().unwrap());
    assert_eq!(ROUTES.load(Relaxed), expected);
    assert_eq!(
        update_4097(running, second.try_into().unwrap()),
        update(init(), &data[1..4158])
    );
    assert_eq!(CALLS.load(Relaxed), usize::from(known & useful != useful));
}

#[test]
fn concurrent() {
    let gate = std::sync::Barrier::new(4);
    std::thread::scope(|scope| {
        for _ in 0..4 {
            scope.spawn(|| {
                gate.wait();
                assert_eq!(crc::calc(b"123456789"), 0xcbf43926);
            });
        }
    });
    let calls = CALLS.load(Relaxed);
    assert_eq!(crc::calc(b"123456789"), 0xcbf43926);
    assert_eq!(CALLS.load(Relaxed), calls);
}
