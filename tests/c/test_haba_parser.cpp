#include "simple_test_framework.h"
#include "HabaParser.h"
#include "HabaData.h"

bool HabaParserTest_FullFile() {
    HabaParser parser;
    std::string raw_text =
        "<content_layer>\n"
        "    Hello World\n"
        "</content_layer>\n"
        "<presentation_layer>\n"
        "    <containers>\n"
        "        div\n"
        "        p\n"
        "    </containers>\n"
        "    <styles>\n"
        "        { color: 'blue' }\n"
        "        { font-size: 16px }\n"
        "    </styles>\n"
        "</presentation_layer>\n"
        "<script_layer>\n"
        "    console.log('init');\n"
        "</script_layer>";
    HabaData data = parser.parse(raw_text);

    ASSERT_EQ(std::string("Hello World"), data.content);
    ASSERT_EQ(size_t(2), data.presentation_items.size());
    ASSERT_EQ(std::string("div"), data.presentation_items[0].first);
    ASSERT_EQ(std::string("{ color: 'blue' }"), data.presentation_items[0].second);
    ASSERT_EQ(std::string("p"), data.presentation_items[1].first);
    ASSERT_EQ(std::string("{ font-size: 16px }"), data.presentation_items[1].second);
    ASSERT_EQ(std::string("console.log('init');"), data.script);
    return true;
}

bool HabaParserTest_MissingScriptLayer() {
    HabaParser parser;
    std::string raw_text =
        "<content_layer>Just content</content_layer>\n"
        "<presentation_layer></presentation_layer>";
    HabaData data = parser.parse(raw_text);
    ASSERT_EQ(std::string("Just content"), data.content);
    ASSERT_EQ(size_t(0), data.presentation_items.size());
    ASSERT_EQ(std::string(""), data.script);
    return true;
}

bool HabaParserTest_MissingContentLayer() {
    HabaParser parser;
    std::string raw_text = "<presentation_layer></presentation_layer>";
    HabaData data = parser.parse(raw_text);
    ASSERT_EQ(std::string(""), data.content);
    return true;
}

bool HabaParserTest_EmptyInput() {
    HabaParser parser;
    HabaData data = parser.parse("");
    ASSERT_EQ(std::string(""), data.content);
    ASSERT_EQ(size_t(0), data.presentation_items.size());
    ASSERT_EQ(std::string(""), data.script);
    return true;
}

bool HabaParserTest_MalformedInput() {
    HabaParser parser;
    std::string raw_text = "<content_layer>Content but no closing tag";
    HabaData data = parser.parse(raw_text);
    ASSERT_EQ(std::string(""), data.content);
    return true;
}

bool same(const HabaData& a, const HabaData& b) {
    return a.content == b.content && a.script == b.script && a.to_do == b.to_do && a.presentation_items == b.presentation_items;
}

// Everything a document can hold comes back from JSON: quotes, backslashes, brackets, control characters, UTF-8.
bool HabaParserTest_JsonRoundTrip() {
    HabaParser parser;
    HabaData d;
    d.content = "He said \"hi\"\nC:\\dir\\\tend\\";
    d.presentation_items = {{"div class=\"a\"", "{ content: \"]\"; }"}, {"p", ""}, {"h1[x]", "{ color: 'red' }, \\"}};
    d.script = std::string("if (a[0] == \"\\n\") { b(\"\b\f\x01\x1f\"); }");
    d.to_do = "Gr\xC3\xBC\xC3\x9F" "e: \"styles\": [ \xE6\x97\xA5 ]";
    HabaData back = parser.fromJson(parser.toJson(d));
    ASSERT_EQ(d.content, back.content);
    ASSERT_EQ(d.script, back.script);
    ASSERT_EQ(d.to_do, back.to_do);
    ASSERT_EQ(d.presentation_items.size(), back.presentation_items.size());
    ASSERT_TRUE(same(d, back));
    ASSERT_TRUE(same(HabaData(), parser.fromJson(parser.toJson(HabaData()))));
    ASSERT_TRUE(same(HabaData(), parser.fromJson("{}")) && same(HabaData(), parser.fromJson("")));
    // Escapes that other programs write; half a pair and what is no number are not taken for characters.
    HabaData other = parser.fromJson("{\"content_layer\": \"\\u0041\\u00DF\\u65e5\\uD83C\\uDF31\\/\", \"to_do\": \"\\uD83C!\\uDF31\\u12G4\\u1\"}");
    ASSERT_EQ(std::string("A\xC3\x9F\xE6\x97\xA5\xF0\x9F\x8C\xB1/"), other.content);
    ASSERT_EQ(std::string("\xEF\xBF\xBD!\xEF\xBF\xBDu12G4u1"), other.to_do);
    ASSERT_TRUE(parser.fromJson("{\"presentation_layer\": {\"containers\": [\"unclosed").presentation_items.empty());
    // More containers than styles, as written by hand.
    HabaData few = parser.fromJson("{\"presentation_layer\": {\"containers\": [\"a\", \"b\"], \"styles\": [\"s\"]}}");
    ASSERT_TRUE(few.presentation_items.size() == 2 && few.presentation_items[0].second == "s" && few.presentation_items[1].second.empty());
    return true;
}

bool HabaParserTest_BuildKeepsToDo() {
    HabaParser parser;
    HabaData d;
    d.content = "Text";
    d.to_do = "Add pictures";
    ASSERT_EQ(std::string("Add pictures"), parser.parse(parser.build(d)).to_do);
    return true;
}

// Large documents used to overflow the stack (recursive std::regex matching of each layer).
bool HabaParserTest_LargeDocument() {
    HabaParser parser;
    const int n = 20000;
    std::string content, containers, styles;
    for (int i = 0; i < n; ++i) {
        content += "Line " + std::to_string(i) + " of a long presentation\n";
        containers += "        p\n";
        styles += "        color: '#112233'; font-size: '14px'\n";
    }
    std::string raw = "<content_layer>\n" + content + "</content_layer>\n<presentation_layer>\n    <containers>\n" +
                      containers + "    </containers>\n    <styles>\n" + styles +
                      "    </styles>\n</presentation_layer>\n<script_layer>\nlet x = 1;\n</script_layer>\n";
    ASSERT_TRUE(raw.size() > 500000);
    HabaData data = parser.parse(raw);
    ASSERT_EQ(size_t(n), data.presentation_items.size());
    ASSERT_EQ(std::string("Line 0 of a long presentation"), data.content.substr(0, 29));
    ASSERT_EQ(std::string("let x = 1;"), data.script);
    // The first closing tag after the opening one ends a layer (non-greedy, as before).
    HabaData two = parser.parse("<content_layer>a</content_layer> x <content_layer>b</content_layer>");
    ASSERT_EQ(std::string("a"), two.content);
    return true;
}

// Register tests
struct TestRegistrar {
    TestRegistrar() {
        add_test_case("HabaParserTest_FullFile", HabaParserTest_FullFile);
        add_test_case("HabaParserTest_MissingScriptLayer", HabaParserTest_MissingScriptLayer);
        add_test_case("HabaParserTest_MissingContentLayer", HabaParserTest_MissingContentLayer);
        add_test_case("HabaParserTest_EmptyInput", HabaParserTest_EmptyInput);
        add_test_case("HabaParserTest_MalformedInput", HabaParserTest_MalformedInput);
        add_test_case("HabaParserTest_JsonRoundTrip", HabaParserTest_JsonRoundTrip);
        add_test_case("HabaParserTest_BuildKeepsToDo", HabaParserTest_BuildKeepsToDo);
        add_test_case("HabaParserTest_LargeDocument", HabaParserTest_LargeDocument);
    }
};

static TestRegistrar registrar_instance;
