// The generator and the benchmark data can become available independently.
let syncBenchmarks = () => {};

// The build supplies one benchmark run per JSON file. All timings are ns/call.
function initBenchmarks() {
    const input = $('bench-input');
    const model = $('bench-model'), language = $('bench-lang');
    const config = $('bench-run'), size = $('bench-size');
    const host = $('chart'), legend = $('legend').tBodies[0];
    const scan = 'Read scan';
    const colors = {
        'xor-fold': '#70ddc9', clmul: '#8bc4ff', interleaved: '#f6cf92',
        word: '#f099bd', byte: '#bf9aff', nibble2: '#bbe08c', nibble: '#ff946f',
        bitwise: '#8ed7f2', zlib: '#b5c3da', 'zlib-ng': '#eca3ff', [scan]: '#ff997f',
    };
    const enabled = new Set(['xor-fold', 'clmul', 'interleaved', 'zlib', 'zlib-ng', scan]);
    const bytes = n => n % 1024 ? n + ' B' : n / 1024 + ' KiB';
    const unique = values => [...new Set(values)];
    const mode = r => r.stream_mib ? 'Streaming' : 'Cached';
    const reference = name => name === scan || name in run.references;
    const showRegion = unique(benchmarks.map(r => r.stream_mib).filter(Boolean)).length > 1;
    function build(r) {
        const version = r.compiler.match(/\d+\.\d+(?:\.\d+)?/);
        const compiler = /\bclang\b/i.test(r.compiler) ? 'Clang' :
            /\bgcc\b/i.test(r.compiler) ? 'GCC' : r.compiler.split(' ')[0];
        const cpu = r.cpu.replace(/^Intel Core /, '');
        return [r.profile, cpu, compiler + (version ? ' ' + version[0] : ''),
            showRegion && r.stream_mib && r.stream_mib + ' MiB'].filter(Boolean).join(' · ');
    }
    let runs, run, series, selection;
    let manualBuild = false;
    let sizeNotice = '';

    function options(select, values, labels = values) {
        const old = select.value;
        select.replaceChildren(...values.map((v, i) => new Option(labels[i], v)));
        if (values.some(v => String(v) === old)) select.value = old;
    }

    // On a generator change prefer the exact model and language, then a
    // labelled example in the same language. Never change the generator.
    function sync(force) {
        const ready = !$('copy').disabled;
        $('bench-sync').disabled = !ready;
        if (!ready) {
            notice();
            return;
        }
        const previous = selection;
        selection = {
            model: matchingModel(formParameters())?.name,
            language: isRust() ? 'Rust' : 'C99',
            algorithm: $('algorithm').value,
        };
        const { model: name, language: lang, algorithm } = selection;
        const sameModel = previous?.language === lang && previous.model === name;
        if (!force && sameModel && (previous.algorithm === algorithm || manualBuild)) {
            // Preserve a manual comparison and any edits to the legend.
            if (previous.algorithm !== algorithm && run.models[model.value].ns[algorithm]) {
                enabled.add(algorithm);
                chooseRun();
            } else {
                notice();
            }
            return;
        }
        manualBuild = false;
        enabled.add(algorithm);
        const same = benchmarks.filter(r => r.language === lang);
        const available = same.length ? same : benchmarks;
        const example = 'CRC-32/ISO-HDLC';
        const target = [name, example].find(m => available.some(r => r.models[m])) ||
            Object.keys(available[0].models)[0];
        const matches = available.filter(r => r.models[target]);
        const measured = matches.filter(r => r.models[target].ns[algorithm]);
        const choices = measured.length ? measured : matches;
        const preferred = choices.find(r => !r.stream_mib && r.profile === 'Default') ||
            choices.find(r => !r.stream_mib) || choices[0];
        input.value = mode(preferred);
        chooseInput(preferred, target);
    }

    function chooseInput(preferred, target) {
        runs = benchmarks.filter(r => mode(r) === input.value);
        const names = unique(runs.flatMap(r => Object.keys(r.models)));
        const old = model.value;
        options(model, names);
        if (target) model.value = target;
        else if (!names.includes(old) && names.includes('CRC-32/ISO-HDLC')) model.value = 'CRC-32/ISO-HDLC';
        chooseModel(preferred);
    }

    function chooseModel(preferred) {
        const available = runs.filter(r => r.models[model.value]);
        options(language, unique(available.map(r => r.language)));
        if (preferred) language.value = preferred.language;
        const matches = available.filter(r => r.language === language.value);
        options(config, matches.map(r => benchmarks.indexOf(r)), matches.map(build));
        if (preferred) config.value = benchmarks.indexOf(preferred);
        else if (run && !matches.includes(run)) {
            const sameBuild = matches.find(r => r.cpu === run.cpu && r.compiler === run.compiler &&
                r.profile === run.profile && r.arch === run.arch);
            const next = sameBuild || matches.find(r => r.profile === 'Default');
            if (next) config.value = benchmarks.indexOf(next);
        }
        chooseRun();
    }

    function notice() {
        const notes = [];
        if ($('bench-sync').disabled || !selection) {
            notes.push('Example measurements. Choose a valid CRC in the generator to match results.');
        } else {
            const { language: lang, model: name, algorithm } = selection;
            if (!benchmarks.some(r => r.language === lang && r.models[name])) {
                notes.push(`No ${lang} measurements for ${name || 'this custom CRC'}. ` +
                    `Showing ${model.value} in ${run.language} as an example.`);
            } else if (name !== model.value || lang !== run.language) {
                notes.push(`The generator still uses ${name} in ${lang}.`);
            }
            if (!run.models[model.value].ns[algorithm]) {
                notes.push(`No ${algorithm} result in this build.`);
            }
            if ((usesInterleave() && $('interleave').value !== '4') || (!isRust() &&
                ($('crc-type').value.trim() || $('table-type').value.trim()))) {
                notes.push('Measurements use default table settings and types.');
            }
        }
        if (sizeNotice) notes.push(sizeNotice);
        $('bench-notice').hidden = !notes.length;
        $('bench-notice').textContent = notes.join(' ');
    }

    function chooseRun() {
        run = benchmarks[config.value];
        const oldSize = size.value;
        options(size, run.sizes, run.sizes.map(bytes));
        sizeNotice = '';
        if (!run.sizes.includes(Number(oldSize))) {
            size.selectedIndex = run.sizes.length - 1;
            if (oldSize) {
                sizeNotice = `${bytes(+oldSize)} was not measured here. Showing ${bytes(+size.value)}.`;
            }
        }
        options($('fold-size'), run.sizes, run.sizes.map(bytes));
        const row = run.models[model.value];
        const buildInfo = [run.version, run.cpu, run.flags.join(' ')].filter(Boolean).join(' · ');
        let caveat = '';
        if (run.language === 'Rust' && run.arch === 'x86_64') {
            if (run.profile === 'Default') {
                caveat = 'Default Rust uses the table fallback for clmul.';
            } else {
                const hasDefault = runs.some(r => r.language === 'Rust' &&
                    r.arch === run.arch && r.profile === 'Default' && r.models[model.value]);
                if (!hasDefault) caveat = 'No default Rust result for this CRC and input. ';
                caveat += 'Portable x86-64 Rust uses the table fallback for clmul.';
            }
        }
        $('bench-build').textContent = caveat ? buildInfo + ' · ' + caveat : buildInfo;
        notice();
        const refs = Object.entries(run.references).filter(([name]) => row.ns[name]);
        $('ref-key').hidden = !refs.length && !run.scan_ns;
        $('input-note').textContent = (run.stream_mib ?
            'Streaming reads successive chunks of a ' + run.stream_mib +
                ' MiB buffer. Memory speed can limit throughput.' :
            'Cached calls reuse the same input buffer. These results can also help predict CRC ' +
                'performance when you checksum each chunk immediately after copying or decompressing it.') +
            (run.scan_ns ? ' The read scan XORs the data without a CRC. A CRC can beat this reference.' : '');
        const versions = refs.map(([name, v]) => name + ' ' + v).join(', ');
        $('bench-meta').textContent = [
            run.version, 'Source SHA-256 ' + run.source.slice(0, 12) + '…',
            run.cpu + ' (' + run.arch + ')', run.memory,
            run.stream_mib ? run.stream_mib + ' MiB streaming input' : 'Cached input',
            run.compiler, run.flags.join(' '), run.driver && 'C driver ' + run.driver, versions,
            run.pin === null ? '' : 'CPU ' + run.pin,
            'Best of ' + run.runs + ' runs after ' + run.ms + ' ms calibration',
        ].filter(Boolean).join(' · ');
        const entries = Object.entries(row.ns);
        if (!entries.some(([name]) => enabled.has(name))) enabled.add(entries[0][0]);
        if (run.scan_ns) entries.push([scan, run.scan_ns]);
        series = entries.map(([name, ns]) => ({
            name, ns, values: ns.map((time, i) => run.sizes[i] / time),
            color: colors[name], reference: reference(name),
        }));
        legend.replaceChildren();
        for (const s of series) {
            const tr = legend.insertRow();
            if (s.reference) tr.className = 'reference';
            const check = document.createElement('input');
            check.type = 'checkbox';
            check.checked = enabled.has(s.name);
            check.onchange = () => {
                if (check.checked) enabled.add(s.name);
                else enabled.delete(s.name);
                update();
            };
            const label = document.createElement('label');
            label.className = 'check';
            label.style.setProperty('--series', s.color);
            const text = document.createElement('span');
            text.textContent = s.name;
            label.append(check, text);
            tr.insertCell().append(label);
            tr.insertCell();
            tr.insertCell();
        }
        update();
    }

    function plot() {
        if (!host.clientWidth) return;
        const active = series.filter(s => enabled.has(s.name));
        const cutoff = active.some(s => s.name === 'xor-fold') ? run.models[model.value].cutoff : null;
        drawChart(host, run.sizes, active, cutoff, Number(size.value), n => {
            size.value = n;
            changeSize();
        });
    }

    function changeSize() {
        sizeNotice = '';
        notice();
        update();
    }

    // One comparison per row, including tied winners at the displayed precision.
    function table(id, heading, columns, rows, latency = false) {
        const table = $(id);
        table.replaceChildren();
        function header(tr, text, scope) {
            const th = document.createElement('th');
            th.scope = scope;
            th.textContent = text;
            tr.append(th);
            return th;
        }
        const head = table.createTHead().insertRow();
        header(head, heading, 'col');
        for (const col of columns) {
            const th = header(head, col, 'col');
            if (reference(col)) th.className = 'reference';
        }
        const body = table.createTBody();
        for (const { label, values, selected } of rows) {
            const tr = body.insertRow();
            if (selected) tr.className = 'selected';
            header(tr, label, 'row');
            const rounded = values.map(v => v == null ? null : Number(v.toFixed(2)));
            const best = (latency ? Math.min : Math.max)(
                ...rounded.filter((v, i) => v !== null && !reference(columns[i])));
            rounded.forEach((v, i) => {
                const td = tr.insertCell();
                if (reference(columns[i])) td.className = 'reference';
                const winner = v === best && !reference(columns[i]);
                const cell = winner ? td.appendChild(document.createElement('strong')) : td;
                cell.textContent = v === null ? '—' : v.toFixed(2);
            });
        }
    }

    function exact() {
        const latency = $('bench-unit').selectedIndex === 1;
        const active = series.filter(s => enabled.has(s.name));
        table('exact', 'Update', active.map(s => s.name), run.sizes.map((n, i) => ({
            label: bytes(n), selected: i === size.selectedIndex,
            values: active.map(s => latency ? s.ns[i] : s.values[i]),
        })), latency);
    }

    function compare(n) {
        const matches = runs.filter(r => r.stream_mib === run.stream_mib &&
            r.models[model.value] && r.sizes.includes(n));
        const names = unique(matches.flatMap(r => Object.keys(r.models[model.value].ns)));
        $('compare-note').textContent = input.value + ' · ' + model.value + ' · ' +
            bytes(n) + ' · GB/s. Best in each row in bold.';
        table('compare', 'Algorithm', matches.map(r => r.language + ' · ' + build(r)),
            names.map(name => ({
                label: name, values: matches.map(r => {
                    const ns = r.models[model.value].ns[name];
                    return ns ? n / ns[r.sizes.indexOf(n)] : null;
                }),
            })));
    }

    function folds(n) {
        const rows = Object.entries(run.models).filter(([, m]) => m.ns.clmul && m.ns['xor-fold']);
        $('fold-comparison').hidden = !rows.length;
        $('fold-size').value = n;
        $('fold-caption').textContent = input.value + ' · ' + run.language + ' · ' + build(run);
        const rates = rows.map(([, m]) => [m.ns.clmul, m.ns['xor-fold']].map(ns => n / ns[size.selectedIndex]));
        const max = Math.max(...rates.flat());
        const body = $('fold-rates').tBodies[0];
        body.replaceChildren();
        rows.forEach(([name, { cutoff }], i) => {
            const tr = body.insertRow();
            const th = document.createElement('th');
            th.scope = 'row';
            const prefix = document.createElement('span');
            prefix.textContent = 'CRC-';
            th.append(prefix, name.slice(4));
            tr.append(th);
            tr.insertCell().textContent = cutoff ? (n >= cutoff ? '✓ ' : '') + bytes(cutoff) : '—';
            for (const rate of rates[i]) {
                const td = tr.insertCell();
                td.textContent = rate.toFixed(2);
                td.className = rate === Math.max(...rates[i]) ? 'rate winner' : 'rate';
                td.style.setProperty('--bar', 100 * rate / max + '%');
            }
            tr.insertCell().textContent = (rates[i][1] / rates[i][0]).toFixed(2) + '×';
        });
    }

    function summary(n, i, measured, best) {
        const names = measured.filter(s => s.ns[i] === best).map(s => s.name);
        const rate = (n / best).toFixed(2) + ' GB/s';
        if (measured.length === 1) {
            return `At ${bytes(n)}, only ${names[0]} was measured in this build (${rate}).`;
        }
        if (names.length > 1) return `At ${bytes(n)}, ${names.join(', ')} tied for first at ${rate}.`;
        const winner = names[0];
        const compare = measured.find(s => s.name === (winner === 'clmul' ? 'xor-fold' : 'clmul'));
        const ratio = compare && compare.ns[i] / best;
        const extra = ratio >= 1.01 ? `, ${ratio.toFixed(2)}× as fast as ${compare.name}` : '';
        return `At ${bytes(n)}, ${winner} was fastest at ${rate}${extra}.`;
    }

    function update() {
        const i = size.selectedIndex, n = run.sizes[i];
        const measured = series.filter(s => !s.reference);
        const best = Math.min(...measured.map(s => s.ns[i]));
        $('bench-summary').textContent = summary(n, i, measured, best);
        const visible = series.filter(s => enabled.has(s.name)).length;
        series.forEach((s, j) => {
            const tr = legend.rows[j];
            tr.classList.toggle('best', !s.reference && s.ns[i] === best);
            tr.querySelector('input').disabled = visible === 1 && enabled.has(s.name);
            tr.cells[1].textContent = s.values[i].toFixed(2);
            tr.cells[2].textContent = s.ns[i].toFixed(2);
        });
        const { cutoff, ns } = run.models[model.value];
        $('fold-note').hidden = !ns['xor-fold'] || !enabled.has('xor-fold');
        $('fold-note').textContent = !cutoff ? 'This build uses the clmul path and its fallbacks.' :
            'XOR folding starts at ' + bytes(cutoff) + ' per update. ' +
            (n < cutoff ? 'At ' + bytes(n) + ' it uses the clmul path.' :
                'The fastest choice depends on the CPU, compiler and alignment.');
        plot();
        exact();
        compare(n);
        folds(n);
    }

    syncBenchmarks = () => sync(false);
    $('bench-sync').onclick = () => sync(true);
    input.onchange = model.onchange = language.onchange = config.onchange = event => {
        manualBuild = true;
        if (event.target === input) chooseInput();
        else if (event.target === config) chooseRun();
        else chooseModel();
    };
    size.onchange = changeSize;
    $('fold-size').onchange = () => {
        size.value = $('fold-size').value;
        changeSize();
    };
    $('bench-unit').onchange = exact;
    $('bench-download').onclick = () => download('universal_crc.json',
        new Blob([JSON.stringify(run, null, 2)], { type: 'application/json' }));
    options(input, unique(benchmarks.map(mode)).sort());
    input.disabled = input.options.length === 1;
    $('bench-panel').hidden = false;
    chooseInput();
    if (!window.ResizeObserver) {
        window.addEventListener('resize', plot);
        window.addEventListener('hashchange', () => requestAnimationFrame(plot));
        return;
    }
    let width;
    new ResizeObserver(([entry]) => {
        if (width !== entry.contentRect.width) {
            width = entry.contentRect.width;
            requestAnimationFrame(plot);
        }
    }).observe(host);
}

// Compare both folds on the same CPU and build as the chart.
function showFoldExample() {
    const models = ['CRC-32/ISO-HDLC', 'CRC-8/SMBUS'];
    const sizes = [1500, 4096, 16384, 65536];
    const run = benchmarks.find(r => !r.stream_mib && r.language === 'C99' &&
        r.models[models[0]]?.cutoff === 4096 && r.models[models[1]]?.cutoff === 1024 &&
        models.every(m => r.models[m].ns.clmul && r.models[m].ns['xor-fold']) &&
        sizes.every(n => r.sizes.includes(n)));
    if (!run) return;
    const figure = $('fold-example');
    for (const model of models) {
        const body = figure.querySelector('table').createTBody();
        const title = document.createElement('th');
        title.scope = 'rowgroup';
        title.colSpan = 4;
        title.textContent = model;
        body.insertRow().append(title);
        const ns = run.models[model].ns;
        for (const n of sizes) {
            const i = run.sizes.indexOf(n);
            const tr = body.insertRow();
            const label = document.createElement('th');
            label.scope = 'row';
            label.textContent = n;
            tr.append(label);
            tr.insertCell().textContent = (n / ns.clmul[i]).toFixed(2);
            tr.insertCell().textContent = (n / ns['xor-fold'][i]).toFixed(2);
            tr.insertCell().textContent = (ns.clmul[i] / ns['xor-fold'][i]).toFixed(2) + '×';
        }
    }
    figure.querySelector('figcaption').textContent =
        'Cached C99 throughput in GB/s · ' + run.version + ' · ' +
        run.cpu + ' · ' + run.compiler + ' ' + run.flags.join(' ');
    figure.hidden = false;
}
