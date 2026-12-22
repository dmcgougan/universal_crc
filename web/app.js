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

// Preserve empty comma-separated items so "20,,60" is reported as an error.
// The generator checks the numeric limits. Keep the original text while typing.
function fixedSizes() {
    const text = $('fixed-size').value.trim();
    if (!text) return [];
    const items = text.split(/\s*,\s*|\s+/);
    if (items.some(item => !/^\d+$/.test(item))) return null;
    const sizes = items.map(item => item.replace(/^0+(?=\d)/, ''));
    return [...new Set(sizes)].sort((a, b) => a - b);
}

// The universal_crc arguments for the form; values are checked by the tool
function toolArguments(sizes) {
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
    if (usesClmul() && $('max-vector-bits').value !== '512') {
        args.push(`--max-vector-bits=${$('max-vector-bits').value}`);
    }
    if ($('tune').value !== 'generic') args.push(`--tune=${$('tune').value}`);
    if (usesInterleave() && $('interleave').value !== '4') {
        args.push(`--interleave=${$('interleave').value}`);
    }
    for (const id of outputFields()) {
        const value = $(id).value.trim();
        if (value && !(id === 'name' && value === 'crc')) {
            args.push(`--${id}=${value}`);
        }
    }
    for (const size of sizes) args.push(`--fixed-size=${size}`);
    for (const id of ['cpu-detect', 'combine', 'test']) {
        if ($(id).checked) args.push('--' + id);
    }
    return args;
}

function isRust() {
    return $('language').value === 'rust';
}

function usesTable() {
    return !['bitwise', 'xor-shift'].includes($('algorithm').value);
}

function usesCustomTypes() {
    return !isRust() && Boolean($('crc-type').value.trim() ||
        (usesTable() && $('table-type').value.trim()));
}

function outputFields() {
    if (isRust()) return ['name'];
    return usesTable() ? ['name', 'crc-type', 'table-type'] : ['name', 'crc-type'];
}

function usesClmul() {
    return ['clmul', 'xor-fold'].includes($('algorithm').value);
}

// The algorithms that take --interleave
function usesInterleave() {
    return $('algorithm').value === 'interleaved' || usesClmul();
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
    const match = message.match(/(?:^|--)(width|poly|init|xorout|name|crc-type|table-type|interleave|fixed-size)\b/);
    if (match) {
        const field = $(match[1]);
        field.closest('details').open = true;
        field.closest('label').after($('status'));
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
        $('tune-help').textContent = '';
        renderUsage(null);
    }
    $('check-details').hidden = $('equivalent').hidden = !current;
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
    const sizes = fixedSizes();
    if (!sizes) {
        showInputError('Use whole numbers separated by commas or spaces in --fixed-size.');
        showOutputCurrent(false);
        return;
    }
    const args = toolArguments(sizes);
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
    // The generator decides whether the profile applies to this polynomial and algorithm.
    const tuning = header.match(/^ \* ARM64 PMULL: (.*)$/m);
    const requested = $('tune').value !== 'generic';
    $('tune-help').textContent = tuning ? `ARM64 PMULL will ${tuning[1]}` :
        requested ? 'This profile has no effect on the selected CRC and algorithm. Output is generic.' :
        'Cortex-A76 tunes long ARM64 PMULL updates. CPU detection stays unchanged.';
    const effective = tuning ? args : args.filter(arg => !arg.startsWith('--tune='));
    $('command').textContent = ['universal_crc', ...effective, '-o', '.'].map(shellWord).join(' ');
    const check = header.match(/^ \*   check +(0x[0-9a-f]+)/m)?.[1];
    if ($('algorithm').value === 'xor-fold') {
        const fold = [...header.matchAll(/^ \* (XOR folding starts at .*|With 512-bit CLMUL, .*|No XOR schedule selected .*)$/gm)]
            .map(match => match[1]).join(' ');
        if (fold) {
            showDescription(fold, fold.startsWith('No XOR') ? 'clmul' : 'xor-fold');
            const source = isRust() ? header : files.get(headerName.replace(/\.h$/, '.c'));
            showFoldPlan(source, p);
        }
    }
    const label = chosenAlias || (!$('model').value && model?.name);
    showOutputCurrent(true);
    const profile = requested && (tuning ? 'Cortex-A76' : 'Generic');
    showStatus([label, profile, `CRC of “123456789” = ${check}`].filter(Boolean).join(' · '), false);
    renderUsage({model, check, args: effective, files, sizes});
    if (pendingScroll) showSection();
}

// Read the actual schedule from the generated implementation, including custom CRCs.
function showFoldPlan(source, params) {
    const plans = /\* (NEON |AVX-512 )?XOR fold: (\w+), (\d+)-byte scratch buffer\s+\* Powers of x\^8: ([\d, ]+)/g;
    const targets = $('fold-targets');
    targets.replaceChildren();
    for (const match of (source ?? '').matchAll(plans)) {
        const details = $('fold-details').content.cloneNode(true);
        renderFold(details, params, match);
        targets.append(details);
    }
    $('fold-plan').hidden = !targets.childElementCount;
}

function renderFold(details, params, [, target, kind, scratch, powers]) {
    const terms = powers.split(', ').map(Number);
    const names = { periodic: 'Periodic XOR', sparse: 'Sparse XOR', mixed: 'Mixed XOR and CLMUL',
        grouped: 'Delayed XOR' };
    const cpu = target === 'NEON ' ? 'ARM64' : target ? 'x86-64 AVX-512' : 'x86-64 AVX2';
    details.querySelector('strong').textContent = cpu + ' · ' + names[kind];
    details.querySelector('.hint').textContent = terms.length + ' terms · ' + terms[0] +
        '-byte span · ' + scratch + '-byte scratch buffer';

    // For even polynomials the CRC's x^width factor can be essential.
    const equation = details.querySelector('.identity');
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
    details.querySelector('.action').textContent = kind === 'periodic' ?
        'Bytes ' + terms[0] + ' positions apart contribute equally, so the loop XORs them together.' :
        'To eliminate a byte, XOR it into the bytes at offsets +' + offsets.join(', +') +
        ' from its position. The generated loop processes whole vectors at once.';
}

function schedule() {
    // Discard pending results and disable downloads during the debounce delay.
    ++generation;
    cancel?.();
    showOutputCurrent(false);
    $('check-details').before($('status'));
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

// The select remains authoritative. Editing a query never changes the CRC.
function setupSearch() {
    const field = $('model-search');
    const picker = $('model');
    const list = $('matches');
    const panel = $('catalogue');
    let active;
    const normalize = name => name.toUpperCase().replace(/[^A-Z0-9]/g, '');

    function close() {
        panel.hidden = true;
        field.setAttribute('aria-expanded', 'false');
        field.removeAttribute('aria-activedescendant');
        field.value = picker.value || 'Custom';
        active = null;
    }

    function highlight(option) {
        if (active) active.setAttribute('aria-selected', 'false');
        active = option;
        if (!option) {
            field.removeAttribute('aria-activedescendant');
            return;
        }
        option.setAttribute('aria-selected', 'true');
        field.setAttribute('aria-activedescendant', option.id);
        option.scrollIntoView({block: 'nearest'});
    }

    function choose(option) {
        picker.value = option.dataset.name;
        picker.dispatchEvent(new Event('change'));
        chosenAlias = option.dataset.alias;
        close();
        if (!picker.value) $('width').focus();
        else field.select();
    }

    function find(query) {
        const raw = query.trim().toUpperCase();
        const key = normalize(raw);
        const results = [];
        for (const {name, aliases} of models) {
            let score = Infinity, alias = '';
            for (const label of [name, ...aliases]) {
                const text = normalize(label);
                const rank = !raw ? 0 : label.toUpperCase() === raw ? 0 :
                    !key ? Infinity : text === key ? 1 : text.startsWith(key) ? 2 :
                    text.includes(key) ? 3 : Infinity;
                if (rank < score) {
                    score = rank;
                    alias = label === name ? '' : label;
                }
            }
            if (score < Infinity) results.push({name, alias, score});
        }
        results.sort((a, b) => a.score - b.score);
        list.replaceChildren();
        $('search-status').textContent = results.length ?
            results.length + (results.length === 1 ? ' model' : ' models') + ' · Select to apply' :
            'No match. Your current CRC is unchanged.';
        const custom = {name: '', alias: ''};
        if (!raw) results.unshift(custom);
        else results.push(custom);
        for (const {name, alias} of results) {
            const option = document.createElement('div');
            option.id = 'match-' + list.childElementCount;
            option.setAttribute('role', 'option');
            option.dataset.name = name;
            option.dataset.alias = alias;
            option.textContent = alias ? alias + ' → ' + name : name || 'Custom parameters…';
            list.append(option);
        }
        panel.hidden = false;
        field.setAttribute('aria-expanded', 'true');
        list.scrollTop = 0;
        highlight(raw && results.length > 1 ? list.firstElementChild : null);
    }

    field.onclick = () => {
        if (panel.hidden) {
            field.value = '';
            find('');
        }
    };
    field.onfocus = () => field.select();
    field.oninput = () => find(field.value);
    field.onblur = close;
    list.onmousedown = e => e.preventDefault();
    list.onclick = e => {
        if (e.target.matches('[role=option]')) choose(e.target);
    };
    field.onkeydown = e => {
        if (e.isComposing) return;
        if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
            e.preventDefault();
            if (panel.hidden) find('');
            const down = e.key === 'ArrowDown';
            const next = down ? active?.nextElementSibling : active?.previousElementSibling;
            highlight(next || active || (down ? list.firstElementChild : list.lastElementChild));
        } else if (e.key === 'Enter' && !panel.hidden) {
            e.preventDefault();
            if (active) choose(active);
        } else if (e.key === 'Escape' && !panel.hidden) {
            e.preventDefault();
            close();
            field.select();
        }
    };
    $('model-native').hidden = true;
    $('model-picker').hidden = false;
    return close;
}

const labels = {
    bitwise: 'Minimal code', nibble: 'Small table', 'xor-shift': 'Table-free shifts',
    byte: 'Byte lookup', word: 'Four-byte lookup', interleaved: 'Parallel lookups',
    clmul: 'Hardware acceleration', 'xor-fold': 'Long buffers'
};

const advice = {
    bitwise: 'Keep the code small and avoid lookup tables.',
    'xor-shift': 'Skip the table on 32-bit or 64-bit CPUs. Try this if most calls process at least four bytes.',
    nibble: 'Use a small 16-entry table when storage is tight.',
    byte: 'A good starting point on microcontrollers with room for a 256-entry table.',
    word: 'Process four bytes at once if you can spare a larger table than byte.',
    interleaved: 'Try parallel table lookups on fast 64-bit CPUs without hardware acceleration.',
    clmul: 'Recommended for most desktops and servers.',
    'xor-fold': 'Try this for large calls on x86-64 or ARM64.'
};

function showDescription(text, algorithm) {
    if (algorithm === 'xor-fold') {
        text += ' Shorter calls and unsupported targets use clmul.';
    }
    $('algorithm-description').textContent = text;
}

function showAlgorithm(algorithms) {
    const algorithm = algorithms.find(a => a.name === $('algorithm').value);
    const detect = usesClmul();
    $('vector-field').hidden = !detect;
    $('cpu-detect-field').hidden = !detect;
    if (!detect) $('cpu-detect').checked = false;
    $('cpu-detect-c').hidden = isRust();
    $('cpu-detect-rust').hidden = !isRust();
    $('acceleration').hidden = !detect;
    $('build-advice').textContent = $('cpu-detect').checked ?
        'Supply your application’s CPU detector.' : isRust() ?
        'Rust uses tables unless you enable CPU features or supply a detector.' :
        'GCC and Clang detect features on x86-64 at runtime.';
    const topic = { bitwise: 'bitwise', byte: 'tables', nibble: 'tables',
        word: 'tables', interleaved: 'interleaving' };
    destinations.set($('algorithm-article'), topic[algorithm.name] || algorithm.name);
    showDescription(advice[algorithm.name] || algorithm.description + '.', algorithm.name);
    $('name-label').textContent = isRust() ? 'Module name' : 'Function and file prefix';
    const prefix = isRust() ? '' : ($('name').value.trim() || 'crc') + '_';
    $('fixed-update').textContent = prefix + 'update_60';
    $('fixed-calc').textContent = prefix + 'calc_60';
    $('crc-type-field').hidden = isRust();
    $('table-type-field').hidden = isRust() || !usesTable();
    $('interleave-field').hidden = $('interleave-help').hidden = !usesInterleave();

    const model = matchingModel(formParameters());
    $('aliases').textContent = model?.aliases.length ?
        `${model.name} is also known as ${model.aliases.join(', ')}.` : '';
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
    if (usesClmul() && $('max-vector-bits').value !== '512') {
        state.set('max-vector-bits', $('max-vector-bits').value);
    }
    if ($('tune').value !== 'generic') state.set('tune', $('tune').value);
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
    const sizes = fixedSizes()?.join(',') ?? $('fixed-size').value.trim();
    if (sizes) state.set('fixed-size', sizes);
    for (const id of ['cpu-detect', 'combine', 'test']) {
        if ($(id).checked) state.set(id, 'true');
    }
    return state;
}

// Keep plain anchors for the static page and carry the form across sections
// when the generator is available. Old article and download URLs point to
// headings inside their new sections.
function prepareArticles() {
    for (const article of document.querySelectorAll('.article')) {
        const toc = article.querySelector('.contents');
        if (toc) {
            for (const heading of article.querySelectorAll('h3[id]')) {
                const link = document.createElement('a');
                link.href = '#' + heading.id;
                link.textContent = heading.dataset.short || heading.textContent;
                if (toc.childElementCount) toc.append(' · ');
                toc.append(link);
            }
            toc.hidden = false;
        }
        const top = document.createElement('a');
        top.className = 'back-top';
        top.href = '#' + article.id;
        top.textContent = 'Back to top ↑';
        article.querySelector('.end').append(top);
    }
}

prepareArticles();
showFoldExample();
const siteTitle = document.title;
const sections = document.querySelectorAll('main > section');
const destinations = new Map(Array.from(document.querySelectorAll('a[href^="#"]:not(.permalink, .example)'),
    link => [link, link.hash.slice(1)]));

function destination() {
    const hash = location.hash.slice(1);
    const id = new URLSearchParams(hash).get('section') || hash;
    const target = $(id);
    return target?.matches('section, h2, h3, details[id].topic, #usage-acceleration, #source, #test, #license, #contact') ? target : $('generate');
}

// Source and build instructions only have their final position after generation.
let pendingScroll = false;
function showSection(event) {
    const target = destination();
    pendingScroll = $('download-all').disabled && ['source', 'usage-acceleration'].includes(target.id);
    const current = target.closest('section') || $('generate');
    for (const section of sections) section.hidden = section !== current;
    const article = current.classList.contains('article');
    $('articles').hidden = !article;
    document.title = article ? current.querySelector('h2').textContent + ' — universal_crc' : siteTitle;
    for (const link of document.querySelectorAll('nav a')) {
        const id = article && link.closest('#sections') ? 'how' : current.id;
        if (destinations.get(link) === id) link.setAttribute('aria-current', 'page');
        else link.removeAttribute('aria-current');
    }
    for (let box = target.closest('details'); box; box = box.parentElement.closest('details')) {
        box.open = true;
    }
    if (current === $('performance')) syncBenchmarks(target.id);

    if (event || target !== current) {
        const focus = target.matches('details') ? target.querySelector('summary') : target;
        if (focus.tabIndex < 0) focus.tabIndex = -1;
        focus.focus({ preventScroll: true });
        if (target === current) window.scrollTo(0, 0);
        else target.scrollIntoView({ block: 'start' });
    }
}

// Keep generator arguments separate from the independently chosen chart.
function generatorParams() {
    const params = new URLSearchParams(location.hash.slice(1));
    if (!location.hash.includes('=')) return new URLSearchParams();
    for (const key of [...params.keys()]) {
        if (key === 'section' || key.startsWith('bench-')) params.delete(key);
    }
    return params;
}

function saveState(updateAddress = true, target = destination()) {
    const state = models.length ? formState() : generatorParams();
    function hash(id, view = benchmarkView) {
        const params = new URLSearchParams(state);
        if (id !== 'generate') params.set('section', id);
        if (view && (id === 'performance' || id === 'choose-algorithm')) {
            for (const [key, value] of view) params.set(key, value);
        }
        return '#' + params;
    }
    for (const [link, id] of destinations) {
        const {bench, model, size} = link.dataset;
        if (!bench) link.hash = hash(id);
        else {
            const run = benchmarks.find(r => r.id === bench);
            const data = run?.models[model]?.ns;
            if (data?.clmul && data['xor-fold'] && run.sizes.includes(Number(size))) {
                link.hash = hash('performance', measurement(run, model, size, 'ns', 'GB/s', 'xor-fold,clmul'));
            }
        }
    }
    for (const link of document.querySelectorAll('a.example')) {
        const params = new URLSearchParams(link.hash.slice(1));
        if (state.get('language') === 'rust') params.set('language', 'rust');
        else params.delete('language');
        link.hash = params;
    }
    if (!updateAddress) return;
    // Keep a direct article URL shareable without the default form settings.
    if (target.closest('.article') && location.hash === '#' + target.id) return;
    history.replaceState(null, '', hash(target.id));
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
            if (guide === $('guide')) document.querySelector('#sections a').click();
            else $('choice-help').open = false;
            $('algorithm').focus();
        });
    }
}

function updateGuide() {
    const width = Number($('width').value);
    const bytes = !usesCustomTypes() && [1, 2, 4, 8].find(n => width > 0 && width <= n * 8);
    const full = $('interleave').value === '1' ? 2048 : 4096;
    const entries = { bitwise: 0, 'xor-shift': 0, nibble: 16, byte: 256, word: 1024,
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
                    label += ' (' + size(256) + ' if built for CLMUL)';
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
                      'table-type', 'fixed-size']) {
        if (state.has(id)) {
            $(id).value = state.get(id);
        }
    }
    for (const id of ['tune', 'max-vector-bits']) {
        if ([...$(id).options].some(o => o.value === state.get(id))) $(id).value = state.get(id);
    }
    $('language').value = state.get('language') === 'rust' ? 'rust' : 'c';
    // Older links used a Rust-only option. An explicit new value takes priority.
    if (isRust() && !state.has('cpu-detect') && state.has('rust-detect')) {
        state.set('cpu-detect', state.get('rust-detect'));
    }
    for (const id of ['refin', 'refout', 'cpu-detect', 'combine', 'test']) {
        if (state.has(id)) {
            $(id).checked = state.get(id) === 'true';
        }
    }
    const requested = state.get('algorithm');
    const available = algorithms.some(a => a.name === requested);
    $('algorithm-notice').hidden = !requested || available;
    if (available) $('algorithm').value = requested;
    $('model').value = state.has('width') ? '' : matchingModel(formParameters())?.name ?? '';
    $('parameters').open = !$('model').value;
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

function enableCopy(button, code) {
    let reset;
    button.addEventListener('click', async () => {
        const text = code.textContent;
        try {
            await navigator.clipboard.writeText(text);
            button.textContent = 'Copied';
        } catch {
            if (text !== code.textContent) return;
            getSelection().selectAllChildren(code);
            button.textContent = 'Copy manually';
        }
        clearTimeout(reset);
        reset = setTimeout(() => { button.textContent = 'Copy'; }, 1500);
    });
}

function setupExamples() {
    for (const code of document.querySelectorAll('#integration pre > code, #help pre > code')) {
        const box = document.createElement('div');
        box.className = 'snippet';
        const button = document.createElement('button');
        button.type = 'button';
        button.textContent = 'Copy';
        button.setAttribute('aria-live', 'polite');
        const pre = code.parentElement;
        pre.replaceWith(box);
        box.append(pre, button);
        enableCopy(button, code);
    }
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
        $('generator').before($('status'));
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
    const narrow = matchMedia('(max-width: 46rem)');
    function labelAlgorithms() {
        for (const option of $('algorithm').options) {
            const label = labels[option.value];
            option.textContent = !narrow.matches && label ? option.value + ' · ' + label : option.value;
        }
    }
    labelAlgorithms();
    narrow.addEventListener('change', labelAlgorithms);
    prepareGuide();
    function restoreForm() {
        $('generator').reset();
        $('algorithm').value = 'clmul';
        loadState(algorithms);
        resetSearch();
        showAlgorithm(algorithms);
        saveState();
    }
    const resetSearch = setupSearch();
    restoreForm();
    window.addEventListener('hashchange', () => {
        const state = generatorParams();
        if (state.has('model') || state.has('width')) {
            if (state.toString() === formState().toString()) return;
            restoreForm();
            schedule();
        }
    });

    function updateForm(event) {
        if (event.target === $('algorithm')) $('algorithm-notice').hidden = true;
        if (event.target.id === 'model') {
            chosenAlias = '';
            const model = models.find((m) => m.name === $('model').value);
            if (model) showModel(model);
            $('parameters').open = !model;
        } else if ($('parameters').contains(event.target)) {
            chosenAlias = '';
            $('model').value = matchingModel(formParameters())?.name ?? '';
        }
        resetSearch();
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
    enableCopy($('copy'), $('code'));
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

setupExamples();
initBenchmarks();
saveState(false);
showSection();
window.addEventListener('hashchange', showSection);
start();
