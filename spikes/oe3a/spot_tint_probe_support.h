#pragma once

#include <string>
#include <vector>

struct fz_context;
struct pdf_obj;

namespace oe3a {

struct Fixture {
    std::string pdf;
};

struct Rule {
    std::string name;
    std::string definitionHash;
    float from;
    float to;
};

Fixture makeFixture(bool inheritedFormPaint);
std::string spotDef(const std::string& name, const std::string& fn);
std::string objectHash(fz_context* ctx, pdf_obj* obj);
std::string resourceSeparationHash(const std::string& path, int pageIndex, const char* key);
std::string fileSha(const std::string& path);
bool runFilter(const std::string& in, const std::string& out, const std::vector<Rule>& rules,
               int* replaced, std::string* error);
int runFormIsolationMatrix();
int runProductionFormGate();
int runOe3bFontFeasibility(bool production = false);

} // namespace oe3a
