// Phase 7.0 numerical spike (standalone, no MuPDF): effective per-axis and worst-direction PPI.
//
// Compares three implementations against independent 120-digit references
// (spikes/phase7_ppi_reference.py -> spikes/evidence/phase7/ppi_reference.csv):
//   stable      the method selected by the plan amendments (double, hypot, FMA determinant)
//   naive-d     the original plan formula sqrt((S -+ sqrt(S^2 - 4 D^2)) / 2), in double
//   naive-f     the same formula evaluated in float (what a careless port of fz_matrix code would do)
//
// Usage: phase7_ppi_spike <ppi_reference.csv>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

enum Cls { Normal = 0, NearSingular = 1, Collapsed = 2, Invalid = 3 };
const char* clsName(int c) {
    static const char* n[] = {"Normal", "NearSingular", "Collapsed", "Invalid"};
    return n[c];
}

struct Geo {
    int cls = Invalid;
    double ppiU = INFINITY, ppiV = INFINITY, ppiMin = INFINITY, ppiMax = INFINITY, ratio = 0;
};

// Kahan's difference of products: a*b - c*d with one rounding error of the final subtraction only.
double diffOfProducts(double a, double b, double c, double d) {
    const double w = c * d;
    const double e = std::fma(-c, d, w);
    const double f = std::fma(a, b, -w);
    return f + e;
}

int classify(double ratio) { return ratio < 1e-9 ? Collapsed : ratio < 1e-4 ? NearSingular : Normal; }

Geo stable(double a, double b, double c, double d, int w, int h) {
    Geo g;
    if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c) || !std::isfinite(d) || w <= 0 || h <= 0) return g;
    const double ulen = std::hypot(a, b), vlen = std::hypot(c, d);
    const double p = a / w, r = b / w, q = c / h, s = d / h;  // J = [[p q],[r s]] points per pixel
    double s1, s2;
    if (ulen > 0 && vlen > 0 && std::fabs(a * c + b * d) <= 1e-15 * ulen * vlen) {
        // Orthogonal columns (rotation, reflection, non-uniform scale): singular values ARE the
        // column norms, which keeps ppiMin == min(ppiU, ppiV) exactly as today's rules compute it.
        const double su = ulen / w, sv = vlen / h;
        s1 = std::max(su, sv);
        s2 = std::min(su, sv);
    } else {
        const double E = (p + s) / 2, F = (p - s) / 2, G = (r + q) / 2, H = (r - q) / 2;
        s1 = std::hypot(E, H) + std::hypot(F, G);
        s2 = std::fabs(diffOfProducts(a, d, b, c)) / (double(w) * double(h)) / s1;  // det from the exact float inputs, not from rounded quotients
    }
    if (!(s1 > 0)) return g;
    g.ratio = s2 / s1;
    g.cls = classify(g.ratio);
    g.ppiU = ulen > 0 ? 72.0 * w / ulen : INFINITY;
    g.ppiV = vlen > 0 ? 72.0 * h / vlen : INFINITY;
    g.ppiMin = 72.0 / s1;
    g.ppiMax = s2 > 0 ? 72.0 / s2 : INFINITY;
    return g;
}

template <class T>
Geo naive(T a, T b, T c, T d, int w, int h) {
    Geo g;
    if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c) || !std::isfinite(d) || w <= 0 || h <= 0) return g;
    const T p = a / w, r = b / w, q = c / h, s = d / h;
    const T S = p * p + q * q + r * r + s * s;
    const T D = std::fabs(p * s - q * r);
    T disc = S * S - T(4) * D * D;
    if (disc < 0) disc = 0;
    const T root = std::sqrt(disc);
    const T s1 = std::sqrt((S + root) / T(2));
    const T s2sq = (S - root) / T(2);
    const T s2 = s2sq > 0 ? std::sqrt(s2sq) : T(0);
    if (!(s1 > 0)) return g;
    g.ratio = double(s2 / s1);
    g.cls = classify(g.ratio);
    g.ppiU = std::hypot(double(a), double(b)) > 0 ? 72.0 * w / std::hypot(double(a), double(b)) : INFINITY;
    g.ppiV = std::hypot(double(c), double(d)) > 0 ? 72.0 * h / std::hypot(double(c), double(d)) : INFINITY;
    g.ppiMin = 72.0 / double(s1);
    g.ppiMax = s2 > 0 ? 72.0 / double(s2) : INFINITY;
    return g;
}

std::vector<std::string> split(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    std::stringstream ss(line);
    while (std::getline(ss, cur, ',')) out.push_back(cur);
    if (!line.empty() && line.back() == ',') out.push_back("");
    return out;
}

double relErr(double x, double ref) {
    if (!std::isfinite(ref)) return std::isfinite(x) ? INFINITY : 0.0;  // reference infinite: x must be infinite
    if (!std::isfinite(x)) return INFINITY;
    return std::fabs(x - ref) / ref;
}

struct Stat {
    long n = 0;
    double maxMin = 0, maxMax = 0, maxU = 0, maxV = 0;
    long classOk = 0;
    long maxInfOk = 0;
    std::string worst;
    void add(const Geo& g, double rU, double rV, double rMin, double rMax, int refCls, const std::string& id) {
        ++n;
        maxU = std::max(maxU, relErr(g.ppiU, rU));
        maxV = std::max(maxV, relErr(g.ppiV, rV));
        const double eMin = relErr(g.ppiMin, rMin);
        const double eMax = relErr(g.ppiMax, rMax);
        if (eMin > maxMin) { maxMin = eMin; worst = id; }
        maxMax = std::max(maxMax, eMax);
        if (g.cls == refCls) ++classOk;
    }
};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: phase7_ppi_spike <ppi_reference.csv>\n");
        return 2;
    }
    std::ifstream in(argv[1]);
    if (!in) {
        std::fprintf(stderr, "cannot open %s\n", argv[1]);
        return 2;
    }
    std::string line;
    std::getline(in, line);  // header
    std::map<std::string, Stat> st[3];
    Stat tot[3];
    long cases = 0, hardFail = 0;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        const auto f = split(line);
        if (f.size() < 14) continue;
        ++cases;
        const std::string id = f[0] + ":" + f[1];
        const double a = std::strtod(f[2].c_str(), nullptr), b = std::strtod(f[3].c_str(), nullptr);
        const double c = std::strtod(f[4].c_str(), nullptr), d = std::strtod(f[5].c_str(), nullptr);
        const int w = std::atoi(f[6].c_str()), h = std::atoi(f[7].c_str());
        const std::string refClass = f[8];
        int refCls = Invalid;
        for (int k = 0; k < 4; ++k) if (refClass == clsName(k)) refCls = k;
        auto num = [](const std::string& s) { return s.empty() ? INFINITY : std::strtod(s.c_str(), nullptr); };
        const double rU = num(f[9]), rV = num(f[10]), rMin = num(f[11]), rMax = num(f[12]);

        const Geo g0 = stable(a, b, c, d, w, h);
        const Geo g1 = naive<double>(a, b, c, d, w, h);
        const Geo g2 = naive<float>(float(a), float(b), float(c), float(d), w, h);
        const Geo* gs[3] = {&g0, &g1, &g2};
        for (int k = 0; k < 3; ++k) {
            if (refCls == Invalid) {
                // Invalid input: the only requirement is that it is classified Invalid.
                Stat& s = st[k][f[1]];
                ++s.n;
                ++tot[k].n;
                if (gs[k]->cls == Invalid) { ++s.classOk; ++tot[k].classOk; }
                continue;
            }
            st[k][f[1]].add(*gs[k], rU, rV, rMin, rMax, refCls, id);
            tot[k].add(*gs[k], rU, rV, rMin, rMax, refCls, id);
        }
        if (g0.cls != refCls) ++hardFail;
    }

    const char* names[3] = {"stable (selected)", "naive-double (plan 5.2 closed form)", "naive-float"};
    std::printf("# Phase 7.0 numerical spike: %ld reference cases\n\n", cases);
    std::printf("Relative error = |computed - reference| / reference; reference = 120-digit decimal.\n");
    std::printf("`class` = computed class equals the reference class (Normal/NearSingular/Collapsed/Invalid).\n\n");
    for (int k = 0; k < 3; ++k) {
        std::printf("## %s\n\n", names[k]);
        std::printf("| category | n | max err ppiU | max err ppiV | max err ppiMin | max err ppiMax | class ok |\n");
        std::printf("|---|---:|---:|---:|---:|---:|---:|\n");
        for (const auto& e : st[k])
            std::printf("| %s | %ld | %.2e | %.2e | %.2e | %.2e | %ld/%ld |\n", e.first.c_str(), e.second.n, e.second.maxU,
                        e.second.maxV, e.second.maxMin, e.second.maxMax, e.second.classOk, e.second.n);
        std::printf("| **all** | %ld | %.2e | %.2e | %.2e | %.2e | %ld/%ld |\n\n", tot[k].n, tot[k].maxU, tot[k].maxV,
                    tot[k].maxMin, tot[k].maxMax, tot[k].classOk, tot[k].n);
        std::printf("worst ppiMin case: %s\n\n", tot[k].worst.c_str());
    }
    std::printf("stable-method class mismatches vs reference: %ld\n", hardFail);
    return hardFail == 0 ? 0 : 1;
}
