function x86Checks(fold, wide, rust) {
    const features = ['pclmulqdq', 'ssse3'];
    if (fold || wide) features.push('avx2');
    if (wide) features.push('vpclmulqdq', 'avx512bw');
    return features.map(feature => {
        const flag = 'CPU_' + feature.toUpperCase();
        if (rust) {
            return `            if std::is_x86_feature_detected!("${feature}") { bits |= crc::${flag}; }`;
        }
        const check = feature === 'pclmulqdq' ? 'pclmul' : feature;
        return `    if (app_has_${check}()) bits |= UC_${flag};`;
    }).join('\n');
}

// The generated module only uses core. The example client can use std.
const rustDetector = (fold, wide) => `

// SAFETY: Report features usable throughout this process on every calling CPU.
unsafe impl crc::CpuDetect for crc::Cpu {
    fn cpu_detect() -> u8 {
        #[cfg(target_arch = "x86_64")]
        {
            let mut bits = 0;
${x86Checks(fold, wide, true)}
            bits
        }
        #[cfg(target_arch = "aarch64")]
        {
            let mut bits = 0;
            if std::arch::is_aarch64_feature_detected!("aes") { bits |= crc::CPU_AES_PMULL; }
            if std::arch::is_aarch64_feature_detected!("crc") { bits |= crc::CPU_CRC32; }
            bits
        }
        #[cfg(not(any(target_arch = "x86_64", target_arch = "aarch64")))]
        { 0 }
    }
}`;

// Only use filenames and parameters from a successful generation.
function renderUsage(output) {
    const rust = isRust();
    $('usage-current').hidden = $('usage-reproduce').hidden = !output;
    $('usage-empty').hidden = Boolean(output);
    $('usage-generic-c').hidden = Boolean(output && !rust);
    $('usage-generic-rust').hidden = Boolean(output && rust);
    $('call').hidden = !output;
    if (!output) {
        $('call-example').textContent = '';
        return;
    }

    const { model, check, args, files, sizes } = output;
    const names = [...files.keys()];
    const first = names[0]; // C header or Rust module
    const stem = first.slice(0, first.lastIndexOf('.'));
    const width = Number($('width').value);
    const algorithm = $('algorithm').value;
    const tests = args.includes('--test');
    const detect = args.includes('--cpu-detect');
    $('usage-hook').hidden = $('usage-runtime').hidden = !detect;
    $('usage-hook-c').hidden = rust;
    $('usage-hook-rust').hidden = !rust;
    $('usage-provider').hidden = $('usage-framework').hidden = rust || !detect;
    $('usage-auto').hidden = $('usage-static').hidden = detect;
    const fold = /XOR folding starts at \d+ bytes on x86-64/.test(files.get(first));
    const wide = files.get(first).includes('CLMUL uses 512-bit vectors');
    $('usage-wide').hidden = $('usage-c-wide').hidden = $('usage-rust-wide').hidden = !wide;
    $('usage-rust-version').hidden = !wide || !detect;
    const armCRC = files.get(first).includes('Little-endian AArch64: use CRC32');
    $('usage-arm-crc').hidden = $('usage-c-crc').hidden = $('usage-rust-crc').hidden = !armCRC;
    const demo = (stem.toLowerCase() === 'example' ? 'demo' : 'example') +
        (rust ? '.rs' : '.c');
    const digits = Math.ceil(width / 4);

    $('usage-selection').textContent = [model?.name ?? `Custom ${width}-bit CRC`,
        rust ? 'Rust' : 'C99', algorithm].join(' · ');
    $('usage-files').textContent = names.join(', ');
    $('usage-c').hidden = rust;
    $('usage-rust').hidden = !rust;
    $('usage-crate').hidden = !rust || !['main', 'lib'].includes(stem);
    $('usage-types').hidden = !usesCustomTypes();
    $('usage-demo').textContent = demo;
    $('usage-check').textContent = check;
    const [size] = sizes;
    $('usage-fixed').hidden = !size;
    $('usage-combine').hidden = !args.includes('--combine');
    $('usage-tests').hidden = !tests;
    $('usage-no-tests').hidden = tests;
    $('build-note').hidden = $('usage-acceleration').hidden = !usesClmul();
    $('usage-target').hidden = detect;
    $('call-note').textContent = detect ? 'Requires your CPU detector.' :
        usesCustomTypes() ? 'Provide your type definitions.' : '';
    $('usage-accel-c').hidden = rust;
    $('usage-accel-rust').hidden = !rust;
    $('usage-avx').hidden = $('usage-xor').hidden = !fold;
    $('usage-cli').textContent = ['universal_crc', ...args, '-o', 'src'].map(shellWord).join(' ');

    if (rust) {
        // A valid file stem can be a Rust keyword. Use a fixed local module name.
        const path = stem === 'crc' ? '' : `#[path = "${first}"]\n`;
        $('call-example').textContent = `${path}mod crc;\nlet result = crc::calc(data);`;
        $('usage-arch').textContent = 'x86-64';
        const features = fold ? '+pclmulqdq,+ssse3,+avx2' : '+pclmulqdq,+ssse3';
        $('usage-fast').textContent = `rustc --edition=2021 -O -C target-feature=${features} ${demo} -o check-crc`;
        $('usage-example').textContent = `${path}mod crc;${detect ? rustDetector(fold, wide) : ''}

fn main() {
    let result = crc::calc(b"123456789");
    println!("0x{:0${digits}x}", result);
}`;
        $('usage-stream').textContent = `let state = crc::update(crc::init(), b"1234");
let result = crc::finalize(crc::update(state, b"56789"));
assert_eq!(result, crc::calc(b"123456789"));`;
        if (size) {
            $('usage-fixed-contract').textContent = 'Rust checks the array length at compile time.';
            $('usage-record').textContent = `static RECORD: [u8; ${size}] = [0; ${size}];
let result = crc::calc_${size}(&RECORD);
let state = crc::update_${size}(crc::init(), &RECORD);
assert_eq!(result, crc::finalize(state));`;
        }
        $('usage-build').textContent = `rustc --edition=2021 -O ${demo} -o check-crc\n./check-crc`;
        $('usage-join').textContent = `let a = crc::calc(b"1234");
let b = crc::calc(b"56789");
let result = crc::combine(a, b, 5);`;
        $('usage-test-command').textContent = `rustc --edition=2021 --test ${detect ? demo : first} -o test-crc\n./test-crc`;
        $('usage-test-result').textContent = 'The tests are part of the module. In Cargo you can also run cargo test.';
    } else {
        const source = `${stem}.c`;
        const prefix = stem.toUpperCase();
        const provider = prefix === 'CPU_DETECT' ? 'cpu.c' : 'cpu_detect.c';
        const sources = detect ? `${source} ${provider}` : source;
        if (detect) {
            $('usage-provider-file').textContent = provider;
            $('usage-provider-code').textContent = `#include "${first}"

uint8_t ${stem}_cpu_detect(void) { return 0; }`;
            $('usage-framework-code').textContent = `#include "${first}"
#include "${prefix === 'APP_CPU' ? 'features_app' : 'app_cpu'}.h"

uint8_t ${stem}_cpu_detect(void)
{
    uint8_t bits = 0;
${x86Checks(fold, wide, false)}
    if (app_has_aes_and_pmull()) bits |= UC_CPU_AES_PMULL;
    if (app_has_arm_crc32()) bits |= UC_CPU_CRC32;
    return bits;
}`;
        }
        const bits = [8, 16, 32, 64].find(n => width <= n);
        const type = $('crc-type').value.trim() || `uint${bits}_t`;
        $('call-example').textContent = `#include "${first}"\n${type} result = ${stem}_calc(data, length);`;
        $('usage-arch').textContent = 'little-endian ARM64';
        const march = armCRC ? 'armv8-a+crypto+crc' : 'armv8-a+crypto';
        $('usage-fast').textContent = `cc -std=c99 -O2 -march=${march} ${demo} ${source} -o check-crc`;
        $('usage-source').textContent = source;
        $('usage-header').textContent = first;
        $('usage-disable-wide').textContent = `-D${prefix}_NO_AVX512`;
        $('usage-disable-crc').textContent = `-D${prefix}_NO_CRC32`;
        $('usage-disable').textContent = `-D${prefix}_NO_CLMUL`;
        $('usage-example').textContent = `#include <stdio.h>
#include "${first}"

int main(void)
{
    ${type} result = ${stem}_calc("123456789", 9);
    printf("0x%0${digits}llx\\n", (unsigned long long)result);
    return 0;
}`;
        $('usage-stream').textContent = `${type} state = ${stem}_init();
state = ${stem}_update(state, "1234", 4);
state = ${stem}_update(state, "56789", 5);
${type} result = ${stem}_final(state);`;
        if (size) {
            $('usage-fixed-contract').textContent =
                `Both functions below read exactly ${size} ${size === '1' ? 'byte' : 'bytes'}. C does not check the buffer length.`;
            $('usage-record').textContent = `static const uint8_t record[${size}] = {0};
${type} result = ${stem}_calc_${size}(record);
${type} state = ${stem}_update_${size}(${stem}_init(), record);
if (result != ${stem}_final(state)) return 1;`;
        }
        $('usage-build').textContent = `cc -std=c99 -O2 ${demo} ${sources} -o check-crc\n./check-crc`;
        $('usage-join').textContent = `${type} a = ${stem}_calc("1234", 4);
${type} b = ${stem}_calc("56789", 5);
${type} result = ${stem}_combine(a, b, 5);`;
        $('usage-test-command').textContent = `cc -std=c99 -O2 ${sources} ${stem}_test.c -o test-crc\n./test-crc`;
        $('usage-test-result').textContent = 'The test program prints OK on success.';
    }
}
