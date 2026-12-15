// The generator on the web page: runs universal_crc, compiled to WebAssembly,
// in the browser whenever the form changes, and shows the files it writes.

import { createWorker, runTool, outputDir } from './wasi.js?v=@ASSETS@';

const $ = (id) => document.getElementById(id);

let tool;               // the compiled WebAssembly module
let worker;             // created on demand, null if unavailable
let cancel;             // stop a search when the form changes
let models = [];        // catalogue models from --list-models
let files = new Map();  // the generated files, by name
let shown = '';         // the file on display
let generation = 0;     // to drop results of older runs
let timer;
let chosenAlias = '';   // the search match, until the model changes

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
    return /^(0[xX])?0*[0-9a-fA-F]{1,16}$/.test(t) ? BigInt('0x' + t.replace(/^0[xX]/, '')) : null;
}

function formParameters() {
    return {
        width: /^\d+$/.test($('width').value) ? Number($('width').value) : NaN,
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
    return ['interleaved', 'clmul', 'xor-fold'].includes($('algorithm').value);
}

function shellWord(arg) {
    return /^[\w@%+=:,./-]+$/.test(arg) ? arg : `'${arg.replace(/'/g, `'\\''`)}'`;
}

function showStatus(text, error) {
    $('status').textContent = text;
    $('status').classList.toggle('error', Boolean(error));
}

// Keep validation in the tool. Reveal the field named in its diagnostic.
function showInputError(message) {
    const match = message.match(/(?:^|--)(width|poly|init|xorout|name|crc-type|table-type|interleave)\b/);
    if (match) {
        const field = $(match[1]);
        field.closest('details').open = true;
        field.setAttribute('aria-invalid', 'true');
        field.setAttribute('aria-describedby', 'status');
        message = message.replace(match[0], field.closest('label').firstChild.textContent.trim());
    }
    showStatus(message, true);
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
    // Both C files can end in _test.c if the chosen prefix ends in _test.
    return Number(b.endsWith('.h')) - Number(a.endsWith('.h')) || a.length - b.length;
}

// Copying and downloading only make sense with current output
function showOutputCurrent(current) {
    if (!current) {
        $('fold-plan').hidden = true;
        $('command').textContent = '';
        renderUsage(null);
    }
    $('check-details').hidden = $('use-files').hidden = $('equivalent').hidden = !current;
    $('output').classList.toggle('stale', !current);
    $('output').inert = !current;
    for (const id of ['copy', 'download-file', 'download-all']) {
        $(id).disabled = !current;
    }
    // A history entry may restore invalid parameters while the chart is visible.
    syncBenchmarks();
}

// Share the compiled module with a worker so polynomial searches leave
// the form responsive. Keep the worker for the next run unless cancelled.
async function generateFiles(args) {
    if (worker !== null) {
        try {
            worker ??= createWorker();
            return await new Promise((resolve, reject) => {
                cancel = () => {
                    worker.terminate();
                    worker = undefined;
                    cancel = undefined;
                    resolve(null);
                };
                worker.onmessage = ({ data }) => data ? resolve(data) : reject();
                worker.onerror = worker.onmessageerror = reject;
                worker.postMessage({ tool, args });
            });
        } catch {
            // Module workers or sharing a WebAssembly.Module may be blocked.
            worker?.terminate();
            worker = null;
        } finally {
            cancel = undefined;
        }
    }
    return runTool(tool, args);
}

async function generate() {
    const run = ++generation;
    const args = toolArguments();
    let result;

    try {
        result = await generateFiles([...args, '-o', outputDir]);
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
    if (result.status !== 0) {
        const message = result.stderr.split('\n')
            .filter((line) => line && !line.startsWith('Try '))
            .map((line) => line.replace(/^universal_crc: /, ''))
            .join(' ');
        showInputError(message || `The generator stopped with status ${result.status}.`);
        showOutputCurrent(false);
        return;
    }
    $('command').textContent = ['universal_crc', ...args, '-o', '.'].map(shellWord).join(' ');
    files = new Map([...result.files].sort(([a], [b]) => fileOrder(a, b)));
    $('download-all').textContent = files.size === 1 ?
        `Download ${files.keys().next().value}` : `Download ZIP · ${files.size} files`;
    $('download-file').hidden = files.size === 1;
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
    const headerName = files.keys().next().value;
    const header = files.get(headerName);
    const check = header.match(/^ \*   check +(0x[0-9a-f]+)/m)?.[1];
    if ($('algorithm').value === 'xor-fold') {
        const fold = header.match(/^ \* (XOR folding starts at .*|No XOR schedule selected .*)$/m);
        if (fold) {
            showDescription(fold[1], fold[1].startsWith('No XOR') ? 'clmul' : 'xor-fold');
            const source = isRust() ? header : files.get(headerName.replace(/\.h$/, '.c'));
            showFoldPlan(source, p);
        }
    }
    const label = (chosenAlias ? chosenAlias + ' → ' : '') + (model?.name ?? 'Custom');
    showOutputCurrent(true);
    showStatus(`${label} · CRC of “123456789” = ${check}`, false);
    renderUsage({model, check, args, files});
}

// Read the actual schedule from the generated implementation, including custom CRCs.
function showFoldPlan(source, params) {
    const plan = source?.match(/\* XOR fold: (\w+), (\d+)-byte scratch buffer\s+\* Powers of x\^8: ([\d, ]+)/);
    $('fold-plan').hidden = !plan;
    if (!plan) return;
    const [, kind, scratch, powers] = plan;
    const terms = powers.split(', ').map(Number);
    const names = { periodic: 'Periodic XOR', sparse: 'Sparse XOR', mixed: 'Mixed XOR and CLMUL' };
    $('fold-kind').textContent = names[kind];
    $('fold-storage').textContent = terms.length + ' terms · ' + terms[0] +
        '-byte span · ' + scratch + '-byte scratch buffer';

    // For even polynomials the CRC's x^width factor can be essential.
    const equation = $('fold-equation');
    equation.replaceChildren();
    function power(base, exponent) {
        const sup = document.createElement('sup');
        sup.textContent = exponent;
        equation.append(base, sup);
    }
    const even = !(params.poly & 1n);
    if (even) {
        power('x', params.width);
        equation.append('(');
    }
    for (const exponent of terms) {
        if (exponent) {
            power('b', exponent);
            equation.append(' + ');
        } else {
            equation.append('1');
        }
    }
    equation.append((even ? ')' : '') + ' ≡ 0 (mod P)');
    const offsets = terms.slice(1).map(t => terms[0] - t);
    $('fold-action').textContent = kind === 'periodic' ?
        'Bytes ' + terms[0] + ' positions apart contribute equally, so the loop XORs them together.' :
        'To eliminate a byte, XOR it into the bytes at offsets +' + offsets.join(', +') +
        ' from its position. The generated loop processes whole vectors at once.';
}

function schedule() {
    // Discard pending results and disable downloads during the debounce delay.
    ++generation;
    cancel?.();
    showOutputCurrent(false);
    showStatus('Generating…', false);
    for (const field of $('generator').querySelectorAll('[aria-invalid]')) {
        field.removeAttribute('aria-invalid');
        field.removeAttribute('aria-describedby');
    }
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

// Search separately from the native picker. Only an explicit choice changes the CRC.
function setupSearch() {
    const panel = $('find-model');
    const search = $('model-search');
    const matches = $('matches');
    const picker = $('model');

    function close() {
        panel.open = false;
        search.value = '';
        picker.focus();
    }

    function add(label, model, alias = '') {
        const button = document.createElement('button');
        button.type = 'button';
        button.textContent = label;
        button.onclick = () => {
            close();
            picker.value = model;
            picker.dispatchEvent(new Event('change'));
            chosenAlias = alias;
        };
        matches.append(button);
    }

    function find() {
        const query = search.value.trim().toUpperCase();
        matches.replaceChildren();
        $('search-status').textContent = '';
        if (!query) return;
        const results = [];
        for (const {name, aliases} of models) {
            const names = [name, ...aliases];
            const exact = names.find(n => n.toUpperCase() === query);
            const match = exact || names.find(n => n.toUpperCase().includes(query));
            if (match) results.push({name, exact, match});
        }
        results.sort((a, b) => Boolean(b.exact) - Boolean(a.exact));
        for (const {name, match} of results) {
            if (match === name) add(name, name);
            else add(match + ' → ' + name, name, match);
        }
        if (results.length) {
            $('search-status').textContent = results.length === 1 ? '1 match' : results.length + ' matches';
        } else {
            $('search-status').textContent = 'No match. Your current CRC is unchanged.';
            add('Enter custom parameters', '');
        }
    }

    panel.ontoggle = () => {
        if (panel.open) {
            find();
            search.focus();
        }
    };
    panel.onkeydown = event => {
        if (event.key === 'Escape') {
            event.preventDefault();
            close();
        }
    };
    search.oninput = find;
}

const advice = {
    bitwise: 'Use when you have no room for a lookup table. Usually the slowest choice.',
    nibble: 'Use a small 16-entry table when storage is tight.',
    nibble2: 'Use a 32-entry table to process both halves of a byte in parallel.',
    byte: 'A good starting point on microcontrollers with room for a 256-entry table.',
    word: 'Process four bytes at once if you can spare a larger table than byte.',
    interleaved: 'Try parallel table lookups on fast 64-bit CPUs without hardware acceleration.',
    clmul: 'Recommended for most desktops and servers.',
    'xor-fold': 'Try this for large calls on x86-64.'
};

function showDescription(text, algorithm) {
    if (algorithm === 'xor-fold') {
        text += ' Shorter calls and unsupported targets use clmul.';
        if (isRust()) text += ' Enable these CPU features at compile time.';
    } else if (algorithm === 'clmul') {
        text += isRust() ? ' Enable CPU features at compile time for acceleration. Otherwise Rust uses tables.' :
            ' Uses hardware acceleration where available and tables elsewhere.';
    }
    $('algorithm-description').textContent = text;
}

function showAlgorithm(algorithms) {
    const algorithm = algorithms.find(a => a.name === $('algorithm').value);
    showDescription(advice[algorithm.name] || algorithm.description + '.', algorithm.name);
    $('name-label').textContent = isRust() ? 'Module name' : 'Function and file prefix';
    $('crc-type-field').hidden = $('table-type-field').hidden = isRust();
    $('interleave-field').hidden = $('interleave-help').hidden = !usesInterleave();

    const model = matchingModel(formParameters());
    $('aliases').textContent = model?.aliases.length ?
        `${model.name} is also known as ${model.aliases.join(', ')}.` : '';
    const options = [];
    for (const id of outputFields()) {
        const value = $(id).value.trim();
        if (value && value !== $(id).defaultValue) options.push(value);
    }
    if (usesInterleave() && $('interleave').value !== '4') {
        options.push('interleave ' + $('interleave').value);
    }
    $('overrides').textContent = options.length ? '· ' + options.join(', ') : '';
    updateGuide();
}

// The form is kept in the address, so a configuration can be shared as a link
function formState() {
    const state = new URLSearchParams();
    const p = formParameters();
    const model = $('model').value && matchingModel(p);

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

// Keep plain anchors for the static page and carry the form across sections
// when the generator is available. Old article and download URLs point to
// headings inside their new sections.
const sections = document.querySelectorAll('main > section');
const destinations = new Map(Array.from(document.querySelectorAll('a[href^="#"]'),
    link => [link, link.hash.slice(1)]));

function destination() {
    const hash = location.hash.slice(1);
    const id = new URLSearchParams(hash).get('section') || hash;
    const target = $(id);
    return target?.matches('section, h2, h3, #test, #license, #contact') ? target : $('generate');
}

function showSection(event) {
    const target = destination();
    const current = target.closest('section') || $('generate');
    for (const section of sections) section.hidden = section !== current;
    for (const link of document.querySelectorAll('nav a')) {
        if (destinations.get(link) === current.id) link.setAttribute('aria-current', 'page');
        else link.removeAttribute('aria-current');
    }
    if (target === $('license')) target.open = true;
    if (current === $('performance') && models.length) syncBenchmarks();

    if (event || target !== current) {
        const focus = target === $('license') ? target.querySelector('summary') : target;
        if (focus.tabIndex < 0) focus.tabIndex = -1;
        focus.focus({ preventScroll: true });
        if (target === current) window.scrollTo(0, 0);
        else target.scrollIntoView({ block: 'start' });
    }
}

function saveState() {
    const state = formState();
    const hash = id => '#' + state + (id === 'generate' ? '' : '&section=' + id);
    for (const [link, id] of destinations) link.hash = hash(id);
    history.replaceState(null, '', hash(destination().id));
}

// Share the static selection guide with the form. Only an explicit button
// press changes the generator. Exploring benchmark data never changes it.
function prepareGuide() {
    const table = $('guide').querySelector('table');
    for (const code of table.querySelectorAll('td:nth-child(2) code')) {
        const button = document.createElement('button');
        button.type = 'button';
        button.dataset.algorithm = code.textContent;
        button.textContent = code.textContent;
        button.setAttribute('aria-label', 'Use ' + code.textContent + ' in the generator');
        code.replaceWith(button);
    }
    $('quick-guide').append(table.cloneNode(true));
    for (const guide of [$('guide'), $('quick-guide')]) {
        const note = document.createElement('p');
        note.className = 'guide-note';
        note.textContent = 'Select an algorithm to use it in the generator.';
        guide.prepend(note);
        guide.addEventListener('click', event => {
            const name = event.target.dataset.algorithm;
            if (!name) return;
            $('algorithm').value = name;
            $('algorithm').dispatchEvent(new Event('change'));
            if (guide === $('guide')) document.querySelector('nav a').click();
            else $('choice-help').open = false;
            $('algorithm').focus();
        });
    }
}

function updateGuide() {
    const width = Number($('width').value);
    const customType = !isRust() && ($('table-type').value.trim() || $('crc-type').value.trim());
    const bytes = !customType && [1, 2, 4, 8].find(n => width > 0 && width <= n * 8);
    const full = $('interleave').value === '1' ? 2048 : 4096;
    const entries = { bitwise: 0, nibble: 16, nibble2: 32, byte: 256, word: 1024,
        interleaved: full, clmul: full, 'xor-fold': full };
    function size(n) {
        if (!bytes || !n) return String(n);
        return n * bytes >= 1024 ? (n * bytes / 1024) + ' KiB' : (n * bytes) + ' B';
    }
    for (const id of ['guide', 'quick-guide']) {
        const table = $(id).querySelector('table');
        table.rows[0].cells[2].textContent = bytes ? 'Table for ' + width + '-bit CRC' : 'Table entries';
        for (const row of table.tBodies[0].rows) {
            const values = [];
            for (const button of row.querySelectorAll('button')) {
                const name = button.dataset.algorithm;
                const selected = $('algorithm').value === name;
                button.classList.toggle('chosen', selected);
                button.setAttribute('aria-pressed', String(selected));
                let label = size(entries[name]);
                if (isRust() && ['clmul', 'xor-fold'].includes(name)) {
                    label += ' (' + size(256) + ' accelerated)';
                }
                values.push(label);
            }
            row.cells[2].textContent = values.join(' or ');
        }
    }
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
    $('model').value = state.has('width') ? '' : matchingModel(formParameters())?.name ?? '';
    $('parameters').open = !$('model').value;
    $('find-model').open = false;
    chosenAlias = '';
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
        $('copy').textContent = 'Copy manually';
    }
    setTimeout(() => { $('copy').textContent = 'Copy'; }, 1500);
}

async function start() {
    let algorithms;
    try {
        const response = await fetch('universal_crc.wasm?v=@ASSETS@');
        tool = await WebAssembly.compile(await response.arrayBuffer());
        models = parseModels((await runTool(tool, ['--list-models'])).stdout);
        algorithms = parseAlgorithms((await runTool(tool, ['--help'])).stdout);
        if (!models.length || !algorithms.length) throw new Error('Empty catalogue');
    } catch (e) {
        $('generator').hidden = true;
        showStatus(`Online generator unavailable. See Command line for offline use. ${e.message}`, true);
        return;
    }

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
    prepareGuide();
    function restoreForm() {
        $('generator').reset();
        $('algorithm').value = 'clmul';
        loadState(algorithms);
        showAlgorithm(algorithms);
        saveState();
    }
    setupSearch();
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
            chosenAlias = '';
            const model = models.find((m) => m.name === $('model').value);
            if (model) showModel(model);
            $('parameters').open = !model;
            $('find-model').open = false;
        } else if ($('parameters').contains(event.target)) {
            chosenAlias = '';
            $('model').value = matchingModel(formParameters())?.name ?? '';
        }
        showAlgorithm(algorithms);
        saveState();
        schedule();
    }
    for (const field of $('generator').elements) {
        if (field === $('model-search')) continue;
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
    const downloadFile = () => download(shown, new Blob([files.get(shown)], { type: 'text/plain' }));
    $('download-file').addEventListener('click', downloadFile);
    $('download-all').addEventListener('click', () => {
        if (files.size === 1) return downloadFile();
        download(`${$('name').value.trim() || 'crc'}.zip`, zip(files));
    });

    $('generator').removeAttribute('inert');
    if (destination() === $('test')) showSection();
    generate();
}

showSection();
window.addEventListener('hashchange', showSection);
start();
initBenchmarks();
showFoldExample();
