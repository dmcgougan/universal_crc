// The generator on the web page: runs universal_crc, compiled to WebAssembly,
// in the browser whenever the form changes, and shows the files it writes.

import { runTool, outputDir } from './wasi.js?v=@ASSETS@';

const $ = (id) => document.getElementById(id);

let tool;               // the compiled WebAssembly module
let models = [];        // catalogue models from --list-models
let files = new Map();  // the generated files, by name
let shown = '';         // the file on display
let generation = 0;     // to drop results of older runs
let timer;

// Models, as listed by --list-models
function parseModels(text) {
    const pattern = /^width=(\d+)\s+poly=(\w+)\s+init=(\w+)\s+refin=(\w+)\s+refout=(\w+)\s+xorout=(\w+)\s+check=(\w+)\s+residue=(\w+)\s+name="([^"]+)"(?:\s+aliases="([^"]*)")?$/;

    return text.split('\n').map((line) => line.match(pattern)).filter(Boolean).map((m) => ({
        width: Number(m[1]),
        poly: BigInt(m[2]),
        init: BigInt(m[3]),
        refin: m[4] === 'true',
        refout: m[5] === 'true',
        xorout: BigInt(m[6]),
        check: m[7],
        name: m[9],
        aliases: m[10] ? m[10].split(',') : [],
    }));
}

// Algorithms and their descriptions, from --help
function parseAlgorithms(text) {
    const lines = text.split('\n');
    const start = lines.indexOf('Algorithms:') + 1;
    const algorithms = [];

    for (const line of lines.slice(start)) {
        const m = line.match(/^ {2}(\S+)\s{2,}(.+)$/);
        if (!m) {
            break;
        }
        algorithms.push({ name: m[1], description: m[2] });
    }
    return algorithms;
}

// A hexadecimal value from the form, or null if it is not one
function hexValue(text) {
    const t = text.trim();
    return /^(0[xX])?[0-9a-fA-F]{1,16}$/.test(t) ? BigInt('0x' + t.replace(/^0[xX]/, '')) : null;
}

function formParameters() {
    return {
        width: Number($('width').value),
        poly: hexValue($('poly').value),
        init: hexValue($('init').value || '0'),
        refin: $('refin').checked,
        refout: $('refout').checked,
        xorout: hexValue($('xorout').value || '0'),
    };
}

function matchingModel(p) {
    return models.find((m) => m.width === p.width && m.poly === p.poly && m.init === p.init &&
        m.refin === p.refin && m.refout === p.refout && m.xorout === p.xorout);
}

function hex(value, width) {
    return '0x' + value.toString(16).padStart(Math.ceil(width / 4), '0');
}

// The universal_crc arguments for the form; values are checked by the tool
function toolArguments() {
    const p = formParameters();
    const model = matchingModel(p);
    const args = isRust() ? ['--language=rust'] : [];

    if (model) {
        args.push(`--model=${model.name}`);
    } else {
        args.push(`--width=${$('width').value.trim()}`, `--poly=${$('poly').value.trim()}`);
        if ($('init').value.trim()) {
            args.push(`--init=${$('init').value.trim()}`);
        }
        if (p.refin) {
            args.push('--refin');
        }
        if (p.refout) {
            args.push('--refout');
        }
        if ($('xorout').value.trim()) {
            args.push(`--xorout=${$('xorout').value.trim()}`);
        }
    }
    args.push(`--algorithm=${$('algorithm').value}`);
    if (usesInterleave() && $('interleave').value !== '4') {
        args.push(`--interleave=${$('interleave').value}`);
    }
    for (const id of outputFields()) {
        const value = $(id).value.trim();
        if (value && !(id === 'name' && value === 'crc')) {
            args.push(`--${id}=${value}`);
        }
    }
    if ($('test').checked) {
        args.push('--test');
    }
    return args;
}

function isRust() {
    return $('language').value === 'rust';
}

function outputFields() {
    return isRust() ? ['name'] : ['name', 'crc-type', 'table-type'];
}

// The algorithms that take --interleave
function usesInterleave() {
    return ['interleaved', 'clmul'].includes($('algorithm').value);
}

function shellWord(arg) {
    return /^[\w@%+=:,./-]+$/.test(arg) ? arg : `'${arg.replace(/'/g, `'\\''`)}'`;
}

function showStatus(text, error) {
    $('check-details').hidden = Boolean(error);
    $('status').textContent = text;
    $('status').classList.toggle('error', Boolean(error));
}

function showFile(name) {
    shown = name;
    $('download-file').textContent = `Download ${name}`;
    $('code').textContent = files.get(name) ?? '';
    for (const tab of $('tabs').children) {
        const selected = tab.textContent === name;
        tab.tabIndex = selected ? 0 : -1;
        tab.setAttribute('aria-selected', String(selected));
        if (selected) $('source').setAttribute('aria-labelledby', tab.id);
    }
}

// Header first, then the source, then the test program
function fileOrder(a, b) {
    const rank = (name) => (name.endsWith('_test.c') ? 2 : name.endsWith('.c') ? 1 : 0);
    return rank(a) - rank(b) || a.localeCompare(b);
}

// Copying and downloading only make sense with current output
function showOutputCurrent(current) {
    $('output').classList.toggle('stale', !current);
    for (const id of ['copy', 'download-file', 'download-all']) {
        $(id).disabled = !current;
    }
}

async function generate() {
    const run = ++generation;
    const args = toolArguments();
    let result;

    try {
        result = await runTool(tool, [...args, '-o', outputDir]);
    } catch (e) {
        if (run === generation) {
            showStatus(`The generator failed: ${e.message}`, true);
            showOutputCurrent(false);
        }
        return;
    }
    if (run !== generation) {
        return;
    }
    $('command').textContent = ['universal_crc', ...args].map(shellWord).join(' ');

    if (result.status !== 0) {
        const message = result.stderr.split('\n')
            .filter((line) => line && !line.startsWith('Try '))
            .map((line) => line.replace(/^universal_crc: /, ''))
            .join(' ');
        showStatus(message || `The generator stopped with status ${result.status}.`, true);
        showOutputCurrent(false);
        return;
    }
    showOutputCurrent(true);

    files = new Map([...result.files].sort(([a], [b]) => fileOrder(a, b)));
    $('tabs').replaceChildren(...[...files.keys()].map((name, i) => {
        const tab = document.createElement('button');
        tab.id = 'file-' + i;
        tab.type = 'button';
        tab.setAttribute('aria-controls', 'source');
        tab.setAttribute('role', 'tab');
        tab.textContent = name;
        tab.addEventListener('click', () => showFile(name));
        return tab;
    }));
    showFile(files.has(shown) ? shown : files.keys().next().value);

    const p = formParameters();
    const model = matchingModel(p);
    const header = files.get([...files.keys()][0]);
    const check = header.match(/^ \*   check +(0x[0-9a-f]+)/m)?.[1];
    $('aliases').textContent = model?.aliases.length ?
        `${model.name} is also known as ${model.aliases.join(', ')}.` : '';
    showStatus(`Check value ${check}`, false);
}

function schedule() {
    // Discard pending results and disable downloads during the debounce delay.
    ++generation;
    showOutputCurrent(false);
    clearTimeout(timer);
    timer = setTimeout(generate, 150);
}

function showModel(model) {
    $('width').value = model.width;
    $('poly').value = hex(model.poly, model.width);
    $('init').value = hex(model.init, model.width);
    $('xorout').value = hex(model.xorout, model.width);
    $('refin').checked = model.refin;
    $('refout').checked = model.refout;
}

function showAlgorithm(algorithms) {
    const algorithm = algorithms.find((a) => a.name === $('algorithm').value);
    $('algorithm-description').textContent = algorithm ? algorithm.description + '.' : '';
    if (isRust() && algorithm?.name === 'clmul') {
        $('algorithm-description').textContent +=
            ' For Rust acceleration, enable pclmulqdq on x86-64 or aes on ARM64.';
    }
    $('name-label').textContent = isRust() ? 'Module name' : 'Function and file prefix';
    $('crc-type-field').hidden = $('table-type-field').hidden = isRust();
    $('interleave-field').hidden = !usesInterleave();
}

// The form is kept in the address, so a configuration can be shared as a link
function formState() {
    const state = new URLSearchParams();
    const p = formParameters();
    const model = matchingModel(p);

    if (model) {
        state.set('model', model.name);
    } else {
        for (const id of ['width', 'poly', 'init', 'xorout']) {
            state.set(id, $(id).value.trim());
        }
        state.set('refin', String(p.refin));
        state.set('refout', String(p.refout));
    }
    state.set('algorithm', $('algorithm').value);
    if (usesInterleave() && $('interleave').value !== '4') {
        state.set('interleave', $('interleave').value);
    }
    if (isRust()) {
        state.set('language', 'rust');
    }
    for (const id of outputFields()) {
        const value = $(id).value.trim();
        if (value && !(id === 'name' && value === 'crc')) {
            state.set(id, value);
        }
    }
    if ($('test').checked) {
        state.set('test', 'true');
    }
    return state;
}

// Plain fragment links also work when JavaScript is unavailable. Enhanced links
// carry the form parameters so reloading a documentation tab keeps the CRC.
const links = [...document.querySelectorAll('nav a')];
const sections = links.map((link) => $(link.hash.slice(1)));

function currentSection() {
    const hash = location.hash.slice(1);
    const id = new URLSearchParams(hash).get('section') || hash;
    return sections.find((section) => section.id === id) || $('generate');
}

function showSection() {
    const current = currentSection();
    sections.forEach((section, i) => {
        section.hidden = section !== current;
        if (section.hidden) {
            links[i].removeAttribute('aria-current');
        } else {
            links[i].setAttribute('aria-current', 'page');
        }
    });
    if (location.hash === '#license') $('license').open = true;
}

function saveState() {
    const state = formState();
    const current = currentSection();
    sections.forEach((section, i) => {
        const suffix = section === $('generate') ? '' : '&section=' + section.id;
        links[i].hash = state + suffix;
        if (section === current && !['#license', '#contact'].includes(location.hash)) {
            history.replaceState(null, '', links[i].hash);
        }
    });
}

function loadState(algorithms) {
    const state = new URLSearchParams(location.hash.slice(1));
    const model = models.find((m) => m.name === state.get('model'));

    if (model) {
        showModel(model);
    }
    for (const id of ['width', 'poly', 'init', 'xorout', 'interleave', 'name', 'crc-type',
                      'table-type']) {
        if (state.has(id)) {
            $(id).value = state.get(id);
        }
    }
    for (const id of ['refin', 'refout', 'test']) {
        if (state.has(id)) {
            $(id).checked = state.get(id) === 'true';
        }
    }
    $('language').value = state.get('language') === 'rust' ? 'rust' : 'c';
    if (algorithms.some((a) => a.name === state.get('algorithm'))) {
        $('algorithm').value = state.get('algorithm');
    }
}

function download(name, blob) {
    const link = document.createElement('a');
    link.href = URL.createObjectURL(blob);
    link.download = name;
    link.click();
    setTimeout(() => URL.revokeObjectURL(link.href), 1000);
}

// CRC-32/ISO-HDLC, for the zip file
const crc32Table = Array.from({ length: 256 }, (_, n) => {
    let c = n;
    for (let k = 0; k < 8; k++) {
        c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    }
    return c >>> 0;
});

function crc32(data) {
    let c = 0xffffffff;
    for (const byte of data) {
        c = crc32Table[(c ^ byte) & 0xff] ^ (c >>> 8);
    }
    return (c ^ 0xffffffff) >>> 0;
}

// A zip file with the files stored uncompressed
function zip(entries) {
    const encoder = new TextEncoder();
    const parts = [];
    const directory = [];
    let offset = 0;

    for (const [name, text] of entries) {
        const nameBytes = encoder.encode(name);
        const data = encoder.encode(text);
        const crc = crc32(data);
        const local = new DataView(new ArrayBuffer(30));
        const central = new DataView(new ArrayBuffer(46));

        local.setUint32(0, 0x04034b50, true);
        local.setUint16(4, 20, true);
        local.setUint16(6, 0x0800, true);           // UTF-8 names
        local.setUint16(12, 0x0021, true);          // 1980-01-01
        local.setUint32(14, crc, true);
        local.setUint32(18, data.length, true);
        local.setUint32(22, data.length, true);
        local.setUint16(26, nameBytes.length, true);

        central.setUint32(0, 0x02014b50, true);
        central.setUint16(4, 20, true);
        central.setUint16(6, 20, true);
        central.setUint16(8, 0x0800, true);
        central.setUint16(14, 0x0021, true);
        central.setUint32(16, crc, true);
        central.setUint32(20, data.length, true);
        central.setUint32(24, data.length, true);
        central.setUint16(28, nameBytes.length, true);
        central.setUint32(42, offset, true);

        parts.push(local, nameBytes, data);
        directory.push(central, nameBytes);
        offset += 30 + nameBytes.length + data.length;
    }

    const size = directory.reduce((sum, part) => sum + part.byteLength, 0);
    const end = new DataView(new ArrayBuffer(22));
    end.setUint32(0, 0x06054b50, true);
    end.setUint16(8, entries.size, true);
    end.setUint16(10, entries.size, true);
    end.setUint32(12, size, true);
    end.setUint32(16, offset, true);
    return new Blob([...parts, ...directory, end], { type: 'application/zip' });
}

async function copyShown() {
    try {
        await navigator.clipboard.writeText(files.get(shown) ?? '');
        $('copy').textContent = 'Copied';
    } catch {
        // Without clipboard access, select the code for copying by hand
        getSelection().selectAllChildren($('code'));
        $('copy').textContent = 'Selected';
    }
    setTimeout(() => { $('copy').textContent = 'Copy'; }, 1500);
}

async function start() {
    try {
        const response = await fetch('universal_crc.wasm?v=@ASSETS@');
        tool = await WebAssembly.compile(await response.arrayBuffer());
    } catch (e) {
        showStatus(`The generator could not be loaded: ${e.message}`, true);
        return;
    }

    models = parseModels((await runTool(tool, ['--list-models'])).stdout);
    const algorithms = parseAlgorithms((await runTool(tool, ['--help'])).stdout);

    for (const model of models) {
        const option = document.createElement('option');
        option.value = model.name;
        option.textContent = model.aliases.length ?
            `${model.name} (${model.aliases.join(', ')})` : model.name;
        $('model').append(option);
    }
    for (const algorithm of algorithms) {
        const option = document.createElement('option');
        option.value = algorithm.name;
        option.textContent = algorithm.name;
        $('algorithm').append(option);
    }
    function restoreForm() {
        $('generator').reset();
        $('algorithm').value = 'clmul';
        loadState(algorithms);
        $('model').value = matchingModel(formParameters())?.name ?? '';
        showAlgorithm(algorithms);
        saveState();
    }
    restoreForm();
    window.addEventListener('hashchange', () => {
        const state = new URLSearchParams(location.hash.slice(1));
        state.delete('section');
        if (state.has('model') || state.has('width')) {
            if (state.toString() === formState().toString()) return;
            restoreForm();
            schedule();
        }
    });

    function updateForm(event) {
        if (event.target.id === 'model') {
            const model = models.find((m) => m.name === $('model').value);
            if (model) {
                showModel(model);
            }
        } else {
            $('model').value = matchingModel(formParameters())?.name ?? '';
        }
        showAlgorithm(algorithms);
        saveState();
        schedule();
    }
    for (const field of $('generator').elements) {
        field.addEventListener(field instanceof HTMLSelectElement ? 'change' : 'input', updateForm);
    }
    $('generator').addEventListener('submit', (event) => event.preventDefault());
    $('tabs').addEventListener('keydown', (event) => {
        const tabs = [...$('tabs').children];
        const index = tabs.indexOf(event.target);
        const next = {
            ArrowLeft: (index + tabs.length - 1) % tabs.length,
            ArrowRight: (index + 1) % tabs.length,
            Home: 0,
            End: tabs.length - 1,
        }[event.key];
        if (next === undefined) return;
        event.preventDefault();
        tabs[next].focus();
        tabs[next].click();
    });
    $('copy').addEventListener('click', copyShown);
    $('download-file').addEventListener('click', () => {
        download(shown, new Blob([files.get(shown) ?? ''], { type: 'text/plain' }));
    });
    $('download-all').addEventListener('click', () => {
        download(`${$('name').value.trim() || 'crc'}.zip`, zip(files));
    });

    generate();
}

showSection();
window.addEventListener('hashchange', showSection);
start();
