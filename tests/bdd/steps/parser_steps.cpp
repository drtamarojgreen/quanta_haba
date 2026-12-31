// Steps for haba_documents.feature and script_analysis.feature.
#include "common.h"
#include "HabaParser.h"
#include "ScriptAnalyzer.h"
#include "html_generator.h"

using bdd::Args;
using bdd::Context;

namespace {
HabaData& data(Context& ctx) { return ctx.get<HabaData>("data"); }
}

BDD_STEP("the .haba document:", [](Context& ctx, const Args&) { ctx.set<std::string>("raw", ctx.docString()); });

BDD_STEP("a generated document with {int} styled lines", [](Context& ctx, const Args& a) {
    std::string content, containers, styles;
    for (int i = 0; i < a.i(0); ++i) {
        content += "Line " + std::to_string(i) + "\n";
        containers += "    p\n";
        styles += "    color: '#112233'\n";
    }
    ctx.set<std::string>("raw", "<content_layer>\n" + content + "</content_layer>\n<presentation_layer>\n<containers>\n" +
                                    containers + "</containers>\n<styles>\n" + styles + "</styles>\n</presentation_layer>\n");
});

BDD_STEP("the document is parsed", [](Context& ctx, const Args&) {
    HabaParser parser;
    ctx.set<HabaData>("data", parser.parse(ctx.get<std::string>("raw")));
});

BDD_STEP("a document with content {string} and script {string}", [](Context& ctx, const Args& a) {
    HabaData d;
    d.content = a.s(0);
    d.script = a.s(1);
    ctx.set<HabaData>("data", d);
});

BDD_STEP("the document has the presentation item {string} styled {string}", [](Context& ctx, const Args& a) {
    data(ctx).presentation_items.emplace_back(a.s(0), a.s(1));
});

BDD_STEP("the document is built and parsed again", [](Context& ctx, const Args&) {
    HabaParser parser;
    ctx.set<HabaData>("data", parser.parse(parser.build(data(ctx))));
});

BDD_STEP("the document is converted to JSON and back", [](Context& ctx, const Args&) {
    HabaParser parser;
    std::string json = parser.toJson(data(ctx));
    ctx.set<std::string>("json", json);
    ctx.set<HabaData>("data", parser.fromJson(json));
});

BDD_STEP("the document is exported to HTML", [](Context& ctx, const Args&) { ctx.set<std::string>("html", generateHtml(data(ctx))); });

BDD_STEP("the content has {int} lines", [](Context& ctx, const Args& a) {
    bdd::expectEq(steps::countLines(data(ctx).content), static_cast<size_t>(a.i(0)), "content lines");
});

BDD_STEP("the content starts with {string}", [](Context& ctx, const Args& a) {
    const std::string& c = data(ctx).content;
    if (c.compare(0, a.s(0).size(), a.s(0)) != 0) bdd::fail("content starts with \"" + c.substr(0, 40) + "\"");
});

BDD_STEP("the content is empty", [](Context& ctx, const Args&) { bdd::expectEq(data(ctx).content, std::string(), "content"); });

BDD_STEP("the presentation items are:", [](Context& ctx, const Args&) {
    auto rows = ctx.rows();
    const auto& items = data(ctx).presentation_items;
    bdd::expectEq(items.size(), rows.size(), "number of presentation items");
    for (size_t i = 0; i < rows.size(); ++i) {
        bdd::expectEq(items[i].first, rows[i]["container"], "container " + std::to_string(i + 1));
        bdd::expectEq(items[i].second, rows[i]["style"], "style " + std::to_string(i + 1));
    }
});

BDD_STEP("there are {int} presentation items", [](Context& ctx, const Args& a) {
    bdd::expectEq(data(ctx).presentation_items.size(), static_cast<size_t>(a.i(0)), "presentation items");
});

BDD_STEP("the script layer is {string}", [](Context& ctx, const Args& a) { bdd::expectEq(data(ctx).script, a.s(0), "script layer"); });
BDD_STEP("the to-do layer is {string}", [](Context& ctx, const Args& a) { bdd::expectEq(data(ctx).to_do, a.s(0), "to-do layer"); });

BDD_STEP("the JSON has the keys {string}, {string} and {string}", [](Context& ctx, const Args& a) {
    const std::string& json = ctx.get<std::string>("json");
    for (size_t i = 0; i < 3; ++i)
        if (json.find("\"" + a.s(i) + "\"") == std::string::npos) bdd::fail("JSON has no key " + a.s(i) + ": " + json);
});

BDD_STEP("the HTML contains {string}", [](Context& ctx, const Args& a) {
    if (ctx.get<std::string>("html").find(a.s(0)) == std::string::npos) bdd::fail("HTML does not contain " + a.s(0));
});

BDD_STEP("{string} comes before {string} in the HTML", [](Context& ctx, const Args& a) {
    const std::string& html = ctx.get<std::string>("html");
    size_t x = html.find(a.s(0)), y = html.find(a.s(1));
    BDD_EXPECT(x != std::string::npos && y != std::string::npos && x < y);
});

// ------------------------------------------------------------------ script analysis
BDD_STEP("the script:", [](Context& ctx, const Args&) { ctx.set<std::string>("script", ctx.docString()); });

BDD_STEP("the script is analysed", [](Context& ctx, const Args&) {
    ctx.set<std::vector<Symbol>>("symbols", findSymbols(ctx.get<std::string>("script")));
    ctx.set<std::vector<Todo>>("todos", findTodos(ctx.get<std::string>("script")));
});

BDD_STEP("the symbol {string} is found as a {string}", [](Context& ctx, const Args& a) {
    for (const auto& s : ctx.get<std::vector<Symbol>>("symbols"))
        if (s.name == a.s(0)) {
            bdd::expectEq(s.type, a.s(1), "type of " + a.s(0));
            return;
        }
    bdd::fail("no symbol named " + a.s(0));
});

BDD_STEP("there are {int} TODO items", [](Context& ctx, const Args& a) {
    bdd::expectEq(ctx.get<std::vector<Todo>>("todos").size(), static_cast<size_t>(a.i(0)), "TODO items");
});

BDD_STEP("TODO {int} reads {string} on line {int}", [](Context& ctx, const Args& a) {
    const auto& todos = ctx.get<std::vector<Todo>>("todos");
    size_t i = static_cast<size_t>(a.i(0) - 1);
    if (i >= todos.size()) bdd::fail("there are only " + std::to_string(todos.size()) + " TODO items");
    bdd::expectEq(todos[i].text, a.s(1), "TODO text");
    bdd::expectEq(todos[i].line, a.i(2), "TODO line");
});
