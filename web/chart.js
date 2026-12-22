// Plot measurements at their actual update sizes on a logarithmic axis.
export function drawChart(host, sizes, series, cutoff, selected, rateUnit, onSelect) {
    const width = Math.max(host.clientWidth, 240);

    const left = 42, right = width - 27;
    const top = 36, bottom = width < 500 ? 210 : 260;
    const first = sizes[0], last = sizes[sizes.length - 1];
    const x = n => first === last ? (left + right) / 2 :
        left + (right - left) * Math.log2(n / first) / Math.log2(last / first);
    const bytes = n => n % 1024 ? n + ' B' : n / 1024 + ' KiB';

    // Round the grid spacing to a readable multiple of a power of ten.
    let peak = 0;
    for (const { values } of series) {
        for (const rate of values) peak = Math.max(peak, rate);
    }
    if (!peak) peak = 1;
    const unit = 10 ** Math.floor(Math.log10(peak / 5));
    const step = [1, 2, 2.5, 5, 10].find(n => n * unit >= peak / 5) * unit;
    const ticks = Math.ceil(peak / step);
    const y = rate => bottom - (bottom - top) * rate / (ticks * step);

    const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
    svg.setAttribute('viewBox', `0 0 ${width} ${bottom + 51}`);
    svg.setAttribute('aria-hidden', 'true');
    svg.style.cssText = 'display:block;width:100%;font-size:12px;cursor:crosshair;user-select:none';
    function add(tag, attrs) {
        const el = document.createElementNS(svg.namespaceURI, tag);
        for (const [key, value] of Object.entries(attrs)) el.setAttribute(key, value);
        svg.append(el);
        return el;
    }
    function label(x, y, text, anchor = 'middle', fill = 'var(--muted)') {
        add('text', { x, y, fill, 'text-anchor': anchor }).textContent = text;
    }

    label(0, 17, rateUnit, 'start');
    for (let i = 0; i <= ticks; i++) {
        const row = y(i * step);
        add('line', { x1: left, x2: right, y1: row, y2: row, stroke: 'var(--border)' });
        label(left - 8, row + 4, Number((i * step).toPrecision(4)), 'end');
    }
    label(width / 2, bottom + 42, 'Bytes per update (log scale)');
    const showPoints = sizes.length * 4 <= right - left;
    if (showPoints) {
        for (const n of sizes) {
            add('line', { x1: x(n), x2: x(n), y1: bottom, y2: bottom + 5, stroke: 'var(--muted)' });
        }
    }
    label(x(first), bottom + 20, bytes(first));
    if (last !== first) {
        const stride = Math.ceil(Math.log2(last / first) * 55 / (right - left));
        for (let n = first * 2 ** stride; n < last; n *= 2 ** stride) {
            if (right - x(n) >= 55) label(x(n), bottom + 20, bytes(n));
        }
        label(right, bottom + 20, bytes(last));
    }

    const index = sizes.indexOf(selected);
    const guide = x(selected);
    add('line', { x1: guide, x2: guide, y1: top, y2: bottom, stroke: 'var(--muted)' });
    if (cutoff >= first && cutoff <= last) {
        const pos = x(cutoff);
        const color = 'var(--gold)';
        add('line', { x1: pos, x2: pos, y1: 23, y2: bottom, stroke: color, 'stroke-dasharray': '4 4' });
        const center = Math.max(100, Math.min(pos, width - 60));
        label(center, 17, 'XOR from ' + bytes(cutoff), 'middle', color);
    }
    for (const { color, values, reference } of series) {
        const points = sizes.map((n, i) => x(n) + ',' + y(values[i])).join(' ');
        add('polyline', {
            points, fill: 'none', stroke: color, 'stroke-width': 2,
            'stroke-linejoin': 'round', 'stroke-dasharray': reference ? '6 4' : 'none'
        });
        if (showPoints) {
            sizes.forEach((n, i) => add('circle', { cx: x(n), cy: y(values[i]), r: 1.8, fill: color }));
        }
    }
    for (const { color, values } of series) {
        add('circle', { cx: guide, cy: y(values[index]), r: 4, fill: color, stroke: 'var(--background)' });
    }

    // Keep focus on the host when a selection change replaces the SVG.
    host.replaceChildren(svg);
    host.tabIndex = 0;
    host.setAttribute('role', 'slider');
    host.setAttribute('aria-label', 'Throughput by bytes per update');
    host.setAttribute('aria-valuemin', first);
    host.setAttribute('aria-valuemax', last);
    host.setAttribute('aria-valuenow', selected);
    const rates = series.map(s => s.name + ' ' + s.values[index].toFixed(2) + ' ' + rateUnit);
    host.setAttribute('aria-valuetext', [bytes(selected), ...rates].join(', '));
    host.onkeydown = event => {
        let next;
        switch (event.key) {
        case 'ArrowRight': case 'ArrowUp': next = Math.min(index + 1, sizes.length - 1); break;
        case 'ArrowLeft': case 'ArrowDown': next = Math.max(index - 1, 0); break;
        case 'Home': next = 0; break;
        case 'End': next = sizes.length - 1; break;
        default: return;
        }
        event.preventDefault();
        onSelect(sizes[next]);
    };
    svg.onclick = event => {
        const box = svg.getBoundingClientRect();
        const pointer = (event.clientX - box.left) * width / box.width;
        const distance = n => Math.abs(x(n) - pointer);
        onSelect(sizes.reduce((a, b) => distance(a) <= distance(b) ? a : b));
    };
}
