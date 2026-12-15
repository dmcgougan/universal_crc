// Only use filenames and parameters from a successful generation.
function renderUsage(output) {
    const rust = isRust();
    $('usage-current').hidden = $('usage-reproduce').hidden = !output;
    $('usage-empty').hidden = Boolean(output);
    $('usage-generic-c').hidden = Boolean(output && !rust);
    $('usage-generic-rust').hidden = Boolean(output && rust);
    if (!output) return;

    const { model, check, args, files } = output;
    const names = [...files.keys()];
    const first = names[0]; // C header or Rust module
    const stem = first.slice(0, first.lastIndexOf('.'));
    const width = Number($('width').value);
    const algorithm = $('algorithm').value;
    const tests = args.includes('--test');
    const fold = files.get(first).includes('XOR folding starts at');
    const demo = (stem.toLowerCase() === 'example' ? 'demo' : 'example') +
        (rust ? '.rs' : '.c');
    const digits = Math.ceil(width / 4);

    $('usage-selection').textContent = [model?.name ?? `Custom ${width}-bit CRC`,
        rust ? 'Rust' : 'C99', algorithm].join(' · ');
    $('usage-files').textContent = names.join(', ');
    $('usage-c').hidden = rust;
    $('usage-rust').hidden = !rust;
    $('usage-crate').hidden = !rust || !['main', 'lib'].includes(stem);
    $('usage-types').hidden = rust || !($('crc-type').value.trim() || $('table-type').value.trim());
    $('usage-demo').textContent = demo;
    $('usage-check').textContent = check;
    $('usage-tests').hidden = !tests;
    $('usage-no-tests').hidden = tests;
    $('usage-acceleration').hidden = algorithm !== 'clmul' && algorithm !== 'xor-fold';
    $('usage-accel-c').hidden = rust;
    $('usage-accel-rust').hidden = !rust;
    $('usage-avx').hidden = $('usage-xor').hidden = !fold;
    $('usage-cli').textContent = ['./universal_crc', ...args, '-o', 'src'].map(shellWord).join(' ');

    if (rust) {
        // A valid file stem can be a Rust keyword. Use a fixed local module name.
        const path = stem === 'crc' ? '' : `#[path = "${first}"]\n`;
        $('usage-example').textContent = `${path}mod crc;

fn main() {
    let result = crc::calc(b"123456789");
    println!("0x{:0${digits}x}", result);
}`;
        $('usage-stream').textContent = `let state = crc::update(crc::init(), b"1234");
let result = crc::finalize(crc::update(state, b"56789"));
assert_eq!(result, crc::calc(b"123456789"));`;
        $('usage-build').textContent = `rustc --edition=2021 -O ${demo} -o check-crc\n./check-crc`;
        $('usage-test-command').textContent = `rustc --edition=2021 --test ${first} -o test-crc\n./test-crc`;
        $('usage-test-result').textContent = 'The tests are part of the module. In Cargo you can also run cargo test.';
    } else {
        const source = `${stem}.c`;
        const bits = [8, 16, 32, 64].find(n => width <= n);
        const type = $('crc-type').value.trim() || `uint${bits}_t`;
        $('usage-source').textContent = source;
        $('usage-header').textContent = first;
        $('usage-disable').textContent = `-D${stem.toUpperCase()}_NO_CLMUL`;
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
        $('usage-build').textContent = `cc -std=c99 -O2 ${demo} ${source} -o check-crc\n./check-crc`;
        $('usage-test-command').textContent = `cc -std=c99 -O2 ${source} ${stem}_test.c -o test-crc\n./test-crc`;
        $('usage-test-result').textContent = 'The test program prints OK on success.';
    }
}
