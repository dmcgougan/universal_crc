// Only expose CPU features usable by this process.
#[cfg(test)]
macro_rules! available {
    ($module:ident) => {{
        #[cfg(target_arch = "x86_64")]
        {
            let mut bits = 0;
            if std::is_x86_feature_detected!("pclmulqdq") {
                bits |= $module::CPU_PCLMULQDQ;
            }
            if std::is_x86_feature_detected!("ssse3") {
                bits |= $module::CPU_SSSE3;
            }
            if std::is_x86_feature_detected!("avx2") {
                bits |= $module::CPU_AVX2;
            }
            if std::is_x86_feature_detected!("vpclmulqdq") {
                bits |= $module::CPU_VPCLMULQDQ;
            }
            if std::is_x86_feature_detected!("avx512bw") {
                bits |= $module::CPU_AVX512BW;
            }
            bits
        }
        #[cfg(target_arch = "aarch64")]
        {
            let mut bits = 0;
            if std::arch::is_aarch64_feature_detected!("aes") {
                bits |= $module::CPU_AES_PMULL;
            }
            if std::arch::is_aarch64_feature_detected!("crc") {
                bits |= $module::CPU_CRC32;
            }
            bits
        }
        #[cfg(not(any(target_arch = "x86_64", target_arch = "aarch64")))]
        {
            0
        }
    }};
}

macro_rules! detector {
    ($module:ident) => {
        // SAFETY: Report only features detected by the standard library.
        unsafe impl $module::CpuDetect for $module::Cpu {
            fn cpu_detect() -> u8 {
                #[cfg(test)]
                {
                    available!($module)
                }
                #[cfg(not(test))]
                {
                    0
                }
            }
        }
    };
}
