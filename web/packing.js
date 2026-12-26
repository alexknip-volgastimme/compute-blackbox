// SPDX-License-Identifier: GPL-3.0-only
// LIB6 owns whole 3840-byte pages. Only the aligned remainder can move.
// Model the firmware's best-fit COW exactly, including existing shared pages.
export function planPacking(sizes, occupied = []) {
    const tail = sizes.map(n => Math.ceil((n % 3840) / 16) * 16);
    const original = sizes.map((_, i) => i);
    const desc = [...original].sort((a,b) => tail[b] - tail[a]);
    function simulate(order) {
        const bins = [...occupied], groups = [];
        let programs = 0;
        for (const i of order) {
            if (!tail[i]) continue;
            let at = -1;
            bins.forEach((used,j) => {
                if (used + tail[i] <= 3840 && (at < 0 || used > bins[at])) at = j;
            });
            if (at < 0) at = bins.push(0)-1;
            (groups[at] ??= []).push(i);
            programs += Math.ceil((bins[at] += tail[i]) / 256);
        }
        return { order, pages: bins.length - occupied.length, programs, groups };
    }
    const candidates = [original, desc, [...desc].reverse()].map(simulate);
    const whole = original.filter(i => !tail[i]);
    for (const {groups} of candidates.slice()) {
        // Small tail first within a planned group can reduce COW write amplification.
        candidates.push(simulate([...whole,...groups.flatMap(g => [...g].sort((a,b)=>tail[a]-tail[b]))]));
    }
    return candidates.sort((a,b) => a.pages-b.pages || a.programs-b.programs)[0].order;
}
