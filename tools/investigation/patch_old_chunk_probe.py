"""Modify a *temporary git-archive copy* of the guarded historical repro.

Diagnostic variants only. Never run against the working source tree.
"""
import pathlib
import sys

root, mode = pathlib.Path(sys.argv[1]), sys.argv[2]
p = root / 'src/drawing/BrushEngine.cpp'
s = (root / 'BrushEngine.original.cpp').read_text(encoding='utf-8')
old = 'auto q=p/kCoverageChunk; if (p%kCoverageChunk < 0) --q; return q;'
assert old in s
if mode == 'fixed':
    s = s.replace(old, 'return p >= 0 ? p / kCoverageChunk : -1 - (-(p + 1) / kCoverageChunk);')
elif mode == 'trace':
    needle = 'if (lx>=kCoverageChunk || ly>=kCoverageChunk) {'
    assert needle in s
    s = s.replace(needle, needle + '''
                    const auto quotient=x/kCoverageChunk, remainder=x%kCoverageChunk;
                    const auto reconstructed=quotient-(remainder<0 ? 1 : 0);
                    const auto alternate=x>=0 ? x/kCoverageChunk : -1-(-(x+1)/kCoverageChunk);
                    const auto yquotient=y/kCoverageChunk, yremainder=y%kCoverageChunk;
                    const auto yreconstructed=yquotient-(yremainder<0 ? 1 : 0);
                    const auto yalternate=y>=0 ? y/kCoverageChunk : -1-(-(y+1)/kCoverageChunk);
                    std::fprintf(stderr,"probe x=%lld q=%lld rem=%lld recomputed=%lld alt=%lld key=%lld y=%lld q=%lld rem=%lld recomputed=%lld alt=%lld key=%lld\\n",(long long)x,(long long)quotient,(long long)remainder,(long long)reconstructed,(long long)alternate,(long long)key.x,(long long)y,(long long)yquotient,(long long)yremainder,(long long)yreconstructed,(long long)yalternate,(long long)key.y);
''')
elif mode != 'baseline':
    raise ValueError(mode)
p.write_text(s, encoding='utf-8')
