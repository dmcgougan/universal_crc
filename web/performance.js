// The generator and the benchmark data can become available independently.
let syncBenchmarks = () => {};
let benchmarkView = null;

function measurement(run, model, size, rate, units, series) {
    return new URLSearchParams({
        'bench-id': run.id, 'bench-model': model, 'bench-size': size,
        'bench-rate': rate, 'bench-unit': units, 'bench-show': series,
    });
}

// The build supplies one benchmark run per JSON file. Each series records ns/call and optionally cycles/call.
function initBenchmarks() {
    const input = $('bench-input'), rate = $('bench-rate'), units = $('bench-unit');
    const rateUnit = () => rate.value === 'cycles' ? 'B/cycle' : 'GB/s';
    const cpu = r => r.cpu.replace(/^Intel Core /, '').replace(' (Cortex-A76)', '');
    const dataset = r => cpu(r) + (r.stream_mib ? ' · stream' : '') +
        (r.revision ? '' : ' · ' + r.version.replace('universal_crc ', 'v'));
    const model = $('bench-model'), language = $('bench-lang');
    const config = $('bench-run'), size = $('bench-size');
    const host = $('chart'), legend = $('legend').tBodies[0];
    const scan = 'Read scan';
    const colors = {
        'xor-fold': 'var(--accent)', clmul: 'var(--heading)', interleaved: 'var(--gold)',
        word: 'var(--word)', byte: 'var(--byte)', nibble: 'var(--nibble)',
        'xor-shift': 'var(--shift)', bitwise: 'var(--bitwise)', zlib: 'var(--zlib)',
        'zlib-ng': 'var(--reference)', 'crc-fast': 'var(--reference)', [scan]: 'var(--scan)',
    };
    const enabled = new Set(['xor-fold', 'clmul', 'interleaved', 'zlib', 'zlib-ng', 'crc-fast', scan]);
    const bytes = n => n % 1024 ? n + ' B' : n / 1024 + ' KiB';
    const unique = values => [...new Set(values)];
    const mode = r => r.stream_mib ? 'Streaming' : 'Cached';
    const references = new Set([scan, ...benchmarks.flatMap(r => Object.keys(r.references))]);
    const reference = name => references.has(name);
    const showRegion = unique(benchmarks.map(r => r.stream_mib).filter(Boolean)).length > 1;
    function build(r) {
        const version = r.compiler.match(/\d+\.\d+(?:\.\d+)?/);
        const compiler = /\bclang\b/i.test(r.compiler) ? 'Clang' :
            /\bgcc\b/i.test(r.compiler) ? 'GCC' : r.compiler.split(' ')[0];
        return [r.profile, compiler + (version ? ' ' + version[0] : ''),
            showRegion && r.stream_mib && r.stream_mib + ' MiB'].filter(Boolean).join(' · ');
    }
    const m7 = 'Cortex-M7';
    let runs, run, series, selection;
    let preferredRate = rate.value;
    let manualBuild = false;
    let sizeNotice = '', linkNotice = '';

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
        // Keep tracking the generator while the M7 tables replace the chart.
        if (input.value === m7 || benchmarkView) {
            notice();
            return;
        }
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
        const preferred = choices.find(r => r === run) ||
            choices.find(r => dataset(r) === input.value) ||
            choices.find(r => r.revision && !r.stream_mib) ||
            choices.find(r => !r.stream_mib && r.profile === 'Default') ||
            choices.find(r => !r.stream_mib) || choices[0];
        input.value = dataset(preferred);
        chooseInput(preferred, target);
    }

    function chooseInput(preferred, target) {
        runs = benchmarks.filter(r => dataset(r) === input.value);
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
            if ((usesInterleave() && $('interleave').value !== '4') || usesCustomTypes()) {
                notes.push('Measurements use default table settings and types.');
            }
            if (usesClmul() && run.arch === 'x86_64') {
                const limit = +$('max-vector-bits').value;
                if (limit < 512 && run.features?.includes('AVX-512')) {
                    notes.push(`This build enables 512-bit vectors. Your generator limit is ${limit} bits.`);
                } else if (limit === 128 && run.models[model.value].cutoff) {
                    notes.push('This build enables AVX2 folding. Your generator limit is 128 bits.');
                }
            }
            if (run.arch === 'aarch64' && name === model.value && lang === run.language &&
                run.models[name].tuned?.includes(algorithm) && $('tune').value !== run.tune) {
                notes.push(`The chart uses --tune=${run.tune} for ${algorithm}. Your selection uses generic tuning.`);
            }
            if (usesClmul() && $('cpu-detect').checked) {
                notes.push('Measurements use the default CPU detection settings.');
            }
            if (fixedSizes()?.length) notes.push('Measurements use the variable-length functions.');
        }
        if (linkNotice) notes.push(linkNotice);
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
        const fallback = run.profile === 'Default' && run.language === 'Rust' &&
            run.arch === 'x86_64' && 'Default Rust uses the table fallback for clmul.';
        const tuning = row.tuned && `--tune=${run.tune} for ${row.tuned.join(' and ')}`;
        $('bench-intro').textContent = run.stream_mib ?
            'Compare streaming throughput by bytes per call. Higher is better.' :
            'Choose the bytes per call. These runs reuse cached data. Higher throughput is better.';
        $('bench-build').textContent = [run.features, tuning, fallback]
            .filter(Boolean).join(' · ');
        notice();
        const refs = Object.entries(run.references).filter(([name]) => row.ns[name]);
        $('ref-key').hidden = !refs.length && !run.scan_ns;
        $('input-note').textContent = (run.stream_mib ?
            'Streaming reads successive chunks of a ' + run.stream_mib +
                ' MiB buffer. Memory speed can limit throughput.' :
            'Cached calls reuse the same input buffer. Streaming from main memory can limit throughput.') +
            (run.scan_ns ? ' The read scan XORs the data without a CRC. A CRC can beat this reference.' : '');
        const versions = refs.map(([name, v]) => name + ' ' + v).join(', ');
        $('bench-meta').textContent = [
            run.code_matches ? 'Generated code matches ' + run.code_matches + ' apart from version comments' :
                run.revision || run.version,
            'Generator SHA-256 ' + run.source.slice(0, 12) + '…',
            run.cpu + ' (' + run.arch + ')', run.memory,
            run.stream_mib ? run.stream_mib + ' MiB streaming input' : 'Cached input',
            'Generator --tune=' + (run.tune || 'generic'), run.compiler, run.flags.join(' '), run.driver && 'C driver ' + run.driver, versions,
            run.pin === null ? '' : 'CPU ' + run.pin,
            'Best of ' + run.runs + ' runs after ' + run.ms + ' ms calibration',
        ].filter(Boolean).join(' · ');
        const entries = Object.entries(row.ns);
        if (!entries.some(([name]) => enabled.has(name))) enabled.add(entries[0][0]);
        if (run.scan_ns) entries.push([scan, run.scan_ns]);
        const cycles = name => name === scan ? run.scan_cycles : row.cycles?.[name];
        const counted = entries.every(([name]) => cycles(name));
        const restoreRate = rate.disabled && counted;
        rate.disabled = !counted;
        rate.options[0].disabled = !counted;
        rate.value = counted ? preferredRate : 'ns';
        options(units, counted ? ['B/cycle', 'cycles/call', 'GB/s', 'ns/call'] : ['GB/s', 'ns/call']);
        if (restoreRate) units.value = rateUnit();
        series = entries.map(([name, ns]) => ({
            name, ns, cycles: cycles(name),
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
                remember();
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
        drawChart(host, run.sizes, active, cutoff, Number(size.value), rateUnit(), n => {
            size.value = n;
            changeSize();
        });
    }

    function changeSize() {
        sizeNotice = '';
        update();
        remember();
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
            if (reference(label)) tr.className = 'reference';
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
        const latency = units.value.endsWith('/call');
        const key = units.value.includes('cycle') ? 'cycles' : 'ns';
        const active = series.filter(s => enabled.has(s.name));
        table('exact', 'Update', active.map(s => s.name), run.sizes.map((n, i) => ({
            label: bytes(n), selected: i === size.selectedIndex,
            values: active.map(s => latency ? s[key][i] : n / s[key][i]),
        })), latency);
    }

    function compare(n) {
        // A published comparison can span generator revisions with different tuning.
        const matches = benchmarks.filter(r => (r.comparison || r.source) === (run.comparison || run.source) &&
            r.stream_mib === run.stream_mib &&
            r.models[model.value] && r.sizes.includes(n));
        const names = unique(matches.flatMap(r => Object.keys(r.models[model.value].ns)));
        $('compare-note').textContent = mode(run) + ' · ' + model.value + ' · ' +
            bytes(n) + ' · ' + rateUnit() + '. Best in each row in bold.';
        table('compare', 'Algorithm', matches.map(r => cpu(r) + '\n' + build(r) +
            (r.models[model.value].tuned ? '\n--tune=' + r.tune : '')),
            names.map(name => ({
                label: name, values: matches.map(r => {
                    const costs = r.models[model.value][rate.value]?.[name];
                    return costs ? n / costs[r.sizes.indexOf(n)] : null;
                }),
            })));
    }

    function folds(n) {
        const rows = Object.entries(run.models).filter(([, m]) => m.ns.clmul && m.ns['xor-fold']);
        $('fold-comparison').hidden = !rows.length;
        $('fold-size').value = n;
        $('fold-caption').textContent = [input.value, run.language, build(run),
            run.tune && run.tune !== 'generic' && '--tune=' + run.tune, rateUnit()].filter(Boolean).join(' · ');
        const rates = rows.map(([, m]) => ['clmul', 'xor-fold'].map(name =>
            n / m[rate.value][name][size.selectedIndex]));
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
        // A 1% display tolerance avoids overstating small timing differences.
        // Ranking, tables and downloads still use the original samples.
        const names = measured.filter(s => best / s.cost[i] >= .99).map(s => s.name);
        const throughput = (n / best).toFixed(2) + ' ' + rateUnit();
        const winner = names[0];
        let text;
        if (measured.length === 1) {
            text = `${winner} was the only generated algorithm measured (${throughput})`;
        } else if (names.length > 1) {
            const last = names.pop();
            text = `${names.join(', ')} and ${last} performed similarly (best generated result ${throughput})`;
        } else {
            text = `${winner} was the fastest generated algorithm at ${throughput}`;
            const {cutoff} = run.models[model.value];
            if (cutoff && n >= cutoff && ['clmul', 'xor-fold'].includes(winner)) {
                const other = measured.find(s => s.name === (winner === 'clmul' ? 'xor-fold' : 'clmul'));
                if (other) text += `, ${(other.cost[i] / best).toFixed(2)}× as fast as ${other.name}`;
            }
        }
        const faster = series.filter(s => s.reference && s.name !== scan && best / s.cost[i] > 1.01);
        const refs = faster.map(s => `${s.name} reached ${s.values[i].toFixed(2)} ${rateUnit()}.`);
        return [`At ${bytes(n)}, ${text}.`, ...refs].join(' ');
    }

    function update() {
        const i = size.selectedIndex, n = run.sizes[i];
        $('rate-label').textContent = rateUnit();
        $('cost-label').textContent = rate.value + '/call';
        for (const s of series) {
            s.cost = s[rate.value];
            s.values = s.cost.map((cost, j) => run.sizes[j] / cost);
        }
        const measured = series.filter(s => !s.reference);
        const best = Math.min(...measured.map(s => s.cost[i]));
        $('bench-summary').textContent = summary(n, i, measured, best);
        const visible = series.filter(s => enabled.has(s.name)).length;
        series.forEach((s, j) => {
            const tr = legend.rows[j];
            tr.classList.toggle('best', !s.reference && s.cost[i] === best);
            tr.querySelector('input').disabled = visible === 1 && enabled.has(s.name);
            tr.cells[1].textContent = s.values[i].toFixed(2);
            tr.cells[2].textContent = s.cost[i].toFixed(2);
        });
        const { cutoff, ns } = run.models[model.value];
        $('fold-note').hidden = !ns['xor-fold'] || !enabled.has('xor-fold');
        $('fold-note').textContent = !cutoff ? 'For this CRC and build, xor-fold uses the clmul implementation at every size.' :
            'XOR folding starts at ' + bytes(cutoff) + ' per update. ' +
            (n < cutoff ? 'At ' + bytes(n) + ' it uses the clmul path.' :
                'The fastest choice depends on the CPU, compiler and alignment.');
        plot();
        exact();
        compare(n);
        folds(n);
    }

    // The M7 measurements have fixed build settings and different units.
    // Leave the last interactive comparison intact while viewing them.
    function showM7(show) {
        $('bench-controls').classList.toggle('m7', show);
        $('bench-intro').hidden = $('bench-panel').hidden = show;
        $('m7-results').hidden = !show;
        if (show) input.value = m7;
        else if (input.value === m7) input.value = dataset(run);
    }

    function view() {
        if (input.value === m7) return new URLSearchParams({'bench-id': 'm7'});
        const names = series.filter(s => enabled.has(s.name)).map(s => s.name);
        return measurement(run, model.value, size.value, rate.value, units.value, names.join(','));
    }

    // Only explicit chart edits pin a comparison. Automatic redraws must not
    // change the URL or overwrite a link while the generator is loading.
    let addressTimer;
    function remember() {
        linkNotice = '';
        $('bench-url').hidden = true;
        benchmarkView = view();
        notice();
        // Coalesce rapid keyboard/slider changes to avoid browser history limits.
        clearTimeout(addressTimer);
        addressTimer = setTimeout(() => {
            if (!$('performance').hidden) saveState(true, $('performance'));
        }, 120);
    }

    function restore(params) {
        const id = params.get('bench-id');
        showM7(id === 'm7');
        if (id === 'm7') return;
        const requested = benchmarks.find(r => r.id === id);
        const build = requested || benchmarks[0];
        const name = params.get('bench-model');
        const available = Object.hasOwn(build.models, name);
        const problems = [];
        if (!requested) problems.push('build');
        if (!available) problems.push('model');
        const n = params.get('bench-size');
        if (!build.sizes.some(v => String(v) === n)) problems.push('size');

        input.value = dataset(build);
        preferredRate = params.get('bench-rate') === 'ns' ? 'ns' : 'cycles';
        chooseInput(build, available ? name : Object.keys(build.models)[0]);
        size.value = problems.includes('size') ? build.sizes.at(-1) : n;
        sizeNotice = '';
        const unit = params.get('bench-unit');
        if (rate.value !== params.get('bench-rate')) problems.push('throughput unit');
        preferredRate = rate.value;
        if ([...units.options].some(o => o.value === unit)) units.value = unit;
        else {
            units.value = rateUnit();
            problems.push('table unit');
        }
        const names = new Set((params.get('bench-show') || '').split(','));
        const visible = series.filter(s => names.has(s.name));
        if (visible.length !== names.size) problems.push('series');
        enabled.clear();
        for (const s of visible.length ? visible : series) enabled.add(s.name);
        if (problems.length) {
            linkNotice = 'Unavailable in this link (' + problems.join(', ') +
                '). Showing the available settings below.';
        }
        chooseRun();
    }

    let automaticView;
    syncBenchmarks = target => {
        if (target) {
            clearTimeout(addressTimer);
            $('bench-url').hidden = true;
            const params = new URLSearchParams(location.hash.slice(1));
            linkNotice = '';
            if (params.has('bench-id') || target === 'cortex-m7') {
                // Back to an unpinned chart should recover its original build and units.
                if (!benchmarkView) automaticView = view();
                if (params.has('bench-id')) restore(params);
                else showM7(true);
                benchmarkView = view();
            } else {
                if (automaticView) restore(automaticView);
                else showM7(false);
                automaticView = null;
                if (benchmarkView) selection = null;
                benchmarkView = null;
            }
            saveState(false);
        }
        sync(false);
    };
    $('bench-sync').onclick = () => {
        automaticView = null;
        benchmarkView = null;
        linkNotice = '';
        $('bench-url').hidden = true;
        sync(true);
        saveState(true, $('performance'));
    };
    const copyLink = $('bench-link');
    copyLink.hidden = false;
    copyLink.onclick = async () => {
        remember();
        clearTimeout(addressTimer);
        saveState(true, $('performance'));
        const url = location.href;
        try {
            await navigator.clipboard.writeText(url);
            copyLink.textContent = 'Copied';
        } catch {
            if (url !== location.href) return;
            const field = $('bench-url');
            field.value = url;
            field.hidden = false;
            field.select();
            copyLink.textContent = 'Copy manually';
        }
        setTimeout(() => { copyLink.textContent = 'Copy link'; }, 1500);
    };
    input.onchange = model.onchange = language.onchange = config.onchange = event => {
        if (event.target === input) {
            showM7(input.value === m7);
            if (input.value === m7) return remember();
        }
        manualBuild = true;
        if (event.target === input) chooseInput();
        else if (event.target === config) chooseRun();
        else chooseModel();
        remember();
    };
    size.onchange = changeSize;
    $('fold-size').onchange = () => {
        size.value = $('fold-size').value;
        changeSize();
    };
    rate.onchange = () => {
        preferredRate = rate.value;
        units.value = rateUnit();
        update();
        remember();
    };
    units.onchange = () => {
        exact();
        remember();
    };
    $('bench-download').onclick = () => download('universal_crc.json',
        new Blob([JSON.stringify(run, null, 2)], { type: 'application/json' }));
    options(input, [...unique(benchmarks.map(dataset)), m7]);
    $('bench-tools').hidden = false;
    chooseInput();
    showM7(false);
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
    const sizes = [1500, 16384, 24576, 65536];
    const run = benchmarks.find(r => !r.stream_mib && r.language === 'C99' &&
        r.cpu === 'Intel Core i5-11400' &&
        r.models[models[0]]?.cutoff === 24576 && r.models[models[1]]?.cutoff === 1024 &&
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
            const link = document.createElement('a');
            link.textContent = n;
            link.href = '#measurements';
            Object.assign(link.dataset, {bench: run.id, model, size: n});
            label.append(link);
            tr.append(label);
            tr.insertCell().textContent = (n / ns.clmul[i]).toFixed(2);
            tr.insertCell().textContent = (n / ns['xor-fold'][i]).toFixed(2);
            tr.insertCell().textContent = (ns.clmul[i] / ns['xor-fold'][i]).toFixed(2) + '×';
        }
    }
    figure.querySelector('figcaption').textContent =
        'Cached C99 throughput in GB/s · ' +
        (run.code_matches ? 'Code matches ' + run.code_matches : run.revision || run.version) + ' · ' +
        run.cpu + ' · ' + run.compiler + ' ' + run.flags.join(' ');
    figure.hidden = false;
}
