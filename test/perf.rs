// Expose generated Rust to the same C timing loop used for generated C.
mod crc;

extern "C" {
    fn exercise(argc: i32, argv: *const *const std::ffi::c_char) -> i32;
}

#[no_mangle]
pub unsafe extern "C" fn rust_crc(p: *const u8, len: usize) -> u64 {
    // The driver passes len initialized bytes from its live input buffer.
    crc::calc(unsafe { std::slice::from_raw_parts(p, len) }) as u64
}

fn main() {
    let args: Vec<_> = std::env::args()
        .map(|s| std::ffi::CString::new(s).unwrap())
        .collect();
    let ptrs: Vec<_> = args.iter().map(|s| s.as_ptr()).collect();
    // exercise reads only the first argc strings, which live through the call.
    std::process::exit(unsafe { exercise(ptrs.len() as i32, ptrs.as_ptr()) });
}
