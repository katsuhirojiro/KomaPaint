// Diagnostic only: isolates the historic expression with a runtime loop and
// forced inlining. It does not replace the guarded full-context regression.
#include <cstdint>
#include <cstdio>
#include <limits>
#if defined(_MSC_VER)
#define FORCE_INLINE __forceinline
#else
#define FORCE_INLINE inline __attribute__((always_inline))
#endif
static FORCE_INLINE std::int64_t historical(std::int64_t p) {
    auto q=p/32; if(p%32<0) --q; return q;
}
static std::int64_t expected(std::int64_t p) {
    return p>=0 ? p/32 : -1-(-(p+1)/32);
}
int main() {
    volatile std::int64_t lower=-65536, upper=65536;
    for(std::int64_t x=lower; x<upper; ++x) {
        const auto actual=historical(x), want=expected(x);
        if(actual!=want) { std::printf("isolated inline mismatch x=%lld got=%lld expected=%lld\n",(long long)x,(long long)actual,(long long)want); return 1; }
    }
    const auto low=std::numeric_limits<std::int64_t>::min();
    if(historical(low)!=expected(low)) return 2;
    std::puts("isolated runtime inline loop agrees with safe formula");
}
