// Development-only decoded-stream source locator experiment. NOT an editor.
#include <mupdf/pdf.h>
#include "export/Sha256.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
#ifdef _WIN32
#define PSAPI_VERSION 2
#include <windows.h>
#include <psapi.h>
#endif
static_assert(FZ_VERSION_MAJOR == 1 && FZ_VERSION_MINOR == 28 && FZ_VERSION_PATCH == 7);
using pdffix::pexport::Sha256;

struct Op { int stream, gen, member, ordinal; std::string hash, token; int64_t begin, end; };
struct Result { std::vector<Op> paints; std::string reason; size_t decoded = 0; };

// MuPDF's lexer handles PDF comments, names, strings and whitespace. This
// restricted grammar is intentionally NOT a complete content-stream parser.
static void lexStream(fz_context* ctx, pdf_obj* ref, int member, Result* out) {
    fz_buffer* buffer = nullptr;
    fz_stream* stm = nullptr;
    pdf_lexbuf lex;
    bool initialized = false;
    fz_var(buffer); fz_var(stm);
    fz_try(ctx) {
        if (!pdf_is_indirect(ctx, ref)) fz_throw(ctx, FZ_ERROR_SYNTAX, "direct stream rejected");
        const int number = pdf_to_num(ctx, ref), gen = pdf_to_gen(ctx, ref);
        buffer = pdf_load_stream(ctx, ref);
        unsigned char* data = nullptr;
        const size_t size = fz_buffer_storage(ctx, buffer, &data);
        if (size > 1024 * 1024) fz_throw(ctx, FZ_ERROR_LIMIT, "decoded stream limit");
        out->decoded += size;
        const std::string hash = Sha256::hashHex(data, size);
        stm = fz_open_memory(ctx, data, size);
        pdf_lexbuf_init(ctx, &lex, PDF_LEXBUF_SMALL);
        initialized = true;
        int ordinal = 0, operands = 0, saves = 0;
        bool clip = false, cmykFill = false, cmykStroke = false;
        while (true) {
            int64_t begin = fz_tell(ctx, stm);
            pdf_token tok = pdf_lex(ctx, stm, &lex);
            const int64_t end = fz_tell(ctx, stm);
            if (tok == PDF_TOK_EOF) break;
            // pdf_lex consumes leading trivia; fz_tell before pdf_lex is
            // not the operator's first byte. Skip comments/whitespace only.
            while (begin < end) {
                unsigned char ch = data[begin];
                if (ch == '%') {
                    while (begin < end && data[begin] != '\r' && data[begin] != '\n') ++begin;
                } else if (ch == 0 || ch == 9 || ch == 10 || ch == 12 ||
                           ch == 13 || ch == 32) ++begin;
                else break;
            }
            if (tok == PDF_TOK_INT || tok == PDF_TOK_REAL || tok == PDF_TOK_NAME) {
                ++operands; continue;
            }
            // All complex PDF operands, including inline images, reject.
            if (tok != PDF_TOK_KEYWORD) { out->reason = "unsupported lexical token"; break; }
            ++ordinal;
            std::string op(lex.scratch);
            int arity = -1;
            if (op == "q") { arity = 0; ++saves; }
            else if (op == "Q") { arity = 0; if (--saves < 0) out->reason = "unbalanced Q"; }
            else if (op == "k") { arity = 4; cmykFill = true; }
            else if (op == "K") { arity = 4; cmykStroke = true; }
            else if (op == "re") arity = 4;
            else if (op == "m" || op == "l") arity = 2;
            else if (op == "c") arity = 6;
            else if (op == "v" || op == "y") arity = 4;
            else if (op == "cm") arity = 6;
            else if (op == "h" || op == "n") arity = 0;
            else if (op == "W" || op == "W*") { arity = 0; clip = true; }
            else if (op == "f" || op == "F" || op == "f*" || op == "S" ||
                     op == "s" || op == "B" || op == "B*" || op == "b" || op == "b*") {
                arity = 0;
                const bool fill = op != "S" && op != "s";
                const bool stroke = op == "S" || op == "s" || op == "B" ||
                                    op == "B*" || op == "b" || op == "b*";
                if (clip || (fill && !cmykFill) || (stroke && !cmykStroke))
                    out->reason = "clip or non-explicit DeviceCMYK";
                if (out->reason.empty())
                    out->paints.push_back({number, gen, member, ordinal, hash, op, begin, end});
            } else out->reason = "unsupported operator: " + op;
            if (!out->reason.empty()) break;
            if (operands != arity) { out->reason = "operand arity mismatch"; break; }
            operands = 0;
        }
        if (out->reason.empty() && (operands || saves))
            out->reason = "trailing operands or unbalanced q";
    }
    fz_always(ctx) {
        if (initialized) pdf_lexbuf_fin(ctx, &lex);
        fz_drop_stream(ctx, stm);
        fz_drop_buffer(ctx, buffer);
    }
    fz_catch(ctx) { out->reason = "MuPDF lexer/decode error"; }
}
static size_t workingSet() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS c = {}; c.cb = sizeof(c);
    return GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof(c)) ? c.WorkingSetSize : 0;
#else
    return 0;
#endif
}
static void lexPage(fz_context* ctx, pdf_document* doc, int page, Result* out) {
    pdf_page* p = nullptr;
    fz_var(p);
    fz_try(ctx) {
        p = pdf_load_page(ctx, doc, page);
        pdf_obj* contents = pdf_page_contents(ctx, p);
        if (pdf_is_array(ctx, contents)) {
            int n = pdf_array_len(ctx, contents);
            for (int i = 0; i < n && out->reason.empty(); ++i)
                lexStream(ctx, pdf_array_get(ctx, contents, i), i, out);
        } else lexStream(ctx, contents, 0, out);
    }
    fz_always(ctx) { if (p) fz_drop_page(ctx, &p->super); }
    fz_catch(ctx) { out->reason = "page loading error"; }
}
int main(int argc, char** argv) {
    if (argc != 2) { std::cerr << "usage: object_editing_m1b_lexer file.pdf\n"; return 2; }
    std::ifstream file(argv[1], std::ios::binary);
    if (!file) return 2;
    std::string bytes((std::istreambuf_iterator<char>(file)), {});
    const auto source = Sha256::hashHex(bytes.data(), bytes.size());
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
    if (!ctx) return 2;
    fz_register_document_handlers(ctx);
    pdf_document* doc = nullptr;
    fz_try(ctx) { doc = pdf_open_document(ctx, argv[1]); }
    fz_catch(ctx) { fz_report_error(ctx); }
    if (!doc) { fz_drop_context(ctx); return 2; }
    int pages = 0;
    fz_try(ctx) { pages = pdf_count_pages(ctx, doc); }
    fz_catch(ctx) { fz_report_error(ctx); }
    bool ok = pages > 0;
    for (int p = 0; p < pages; ++p) {
        Result result;
        auto before = workingSet();
        auto start = std::chrono::steady_clock::now();
        lexPage(ctx, doc, p, &result);
        auto ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        if (!result.reason.empty()) { std::cout << "page=" << p << " REJECT " << result.reason << "\n"; ok = false; }
        else for (const auto& op : result.paints)
            std::cout << "g1/" << source << "/p" << p << "/stream" << op.stream
                      << ":" << op.gen << "/member" << op.member << "/decoded" << op.hash
                      << "/op" << op.ordinal << ":" << op.token << "@"
                      << op.begin << ".." << op.end << "\n";
        std::cout << "page=" << p << " decoded_bytes=" << result.decoded
                  << " lex_ms=" << ms << " working_set_delta_bytes="
                  << static_cast<long long>(workingSet()) - static_cast<long long>(before)
                  << " source_events=" << result.paints.size() << "\n";
    }
    fz_drop_document(ctx, &doc->super);
    fz_drop_context(ctx);
    std::ifstream verify(argv[1], std::ios::binary);
    std::string after((std::istreambuf_iterator<char>(verify)), {});
    if (Sha256::hashHex(after.data(), after.size()) != source) return 1;
    return ok ? 0 : 1;
}
