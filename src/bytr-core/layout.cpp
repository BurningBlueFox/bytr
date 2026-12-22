module;
#include <algorithm>
#include <numeric>
#include <vector>

module bytr.core;

namespace bytr {
const Run& Layout::at(Size byte) const {
    return *std::upper_bound(runs.begin(), runs.end(), byte,
        [](Size b, const Run& run) { return b < run.end; });
}

Layout layout(const Record& r, bool reorder) {
    if (!r.reason.empty() || r.fields.empty() || r.size <= 0 || r.align <= 0 || r.size % r.align)
        return {};
    Layout out;
    out.order.resize(r.fields.size());
    out.offset.resize(r.fields.size());
    std::iota(out.order.begin(), out.order.end(), 0);
    if (reorder)
        std::stable_sort(out.order.begin(), out.order.end(), [&](int a, int b) {
            return r.fields[a].align > r.fields[b].align;
        });

    Size end = 0;
    auto gap = [&](Size n, int kind) {
        if (n) out.runs.push_back({end, end + n, kind});
        out.padding += n;
        end += n;
    };
    auto rounding = [&](Size a) { return (a - end % a) % a; };
    for (int id : out.order) {
        const Field& f = r.fields[id];
        if (f.size <= 0 || f.align <= 0 || f.bitWidth >= 0 || f.bitOffset < 0 || f.bitOffset % 8)
            return {};
        Size skip = reorder ? rounding(f.align) : f.bitOffset / 8 - end;
        if (skip < 0 || skip > r.size - end || f.size > r.size - end - skip) return {};
        gap(skip, pad);
        out.offset[id] = end;
        out.runs.push_back({end, end + f.size, id});
        end += f.size;
    }
    Size last = reorder ? rounding(r.align) : r.size - end;
    if (last > r.size - end || (reorder && end + last == r.size)) return {};
    gap(last, tail);
    out.size = end;
    return out;
}
} // namespace bytr
