#include "simple_test_framework.h"
#include "EditorLogic.h"
#include "StringUtils.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#ifndef _WIN32
#include <sys/stat.h>
#endif

// cli_editor.cpp (built with TESTING: no main)
extern std::map<std::string, std::string> quanta_config;
void load_quanta_config();
void process_command(const std::string& command, EditorState& state, bool& running);
void load_file(EditorState& state);
void save_file(const EditorState& state);
void run_model_demo(EditorState& state);
std::string call_quanta_model(const std::string& task);
void editor_loop(EditorState& state);

bool CliLogicTest_ToggleComment() {
    EditorState state;
    state.lines = {"  int x = 0;", "//  int y = 1;"};

    state.cursor_line = 0;
    toggle_comment(state);
    ASSERT_EQ(std::string("//  int x = 0;"), state.lines[0]);

    toggle_comment(state);
    ASSERT_EQ(std::string("  int x = 0;"), state.lines[0]);

    state.cursor_line = 1;
    toggle_comment(state);
    ASSERT_EQ(std::string("  int y = 1;"), state.lines[1]);

    return true;
}

bool CliLogicTest_GenerateGuardSymbol() {
    ASSERT_EQ(std::string("INCLUDE_HABA_H"), generate_guard_symbol("include/haba.h"));
    ASSERT_EQ(std::string("SRC_MAIN_HPP"), generate_guard_symbol("src/main.hpp"));
    ASSERT_EQ(std::string("MY_FILE_H"), generate_guard_symbol("my-file.h"));
    return true;
}

// Register tests
bool CliEditor_CommandsLoadSave() {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "haba_cli_editor_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    EditorState st;
    st.ci_mode = true;
    st.file_path = (dir / "missing.h").string();
    load_file(st);  // a new file
    ASSERT_TRUE(st.lines.empty());
    bool running = true;
    process_command("int a;", st, running);  // plain text inserts a line below the cursor
    process_command("int b;", st, running);
    ASSERT_EQ(size_t(2), st.lines.size());
    ASSERT_EQ(1, st.cursor_line);
    process_command(":p", st, running);
    ASSERT_EQ(0, st.cursor_line);
    process_command(":p", st, running);  // stays at the top
    ASSERT_EQ(0, st.cursor_line);
    process_command(":n", st, running);
    process_command(":n", st, running);  // stays at the bottom
    ASSERT_EQ(1, st.cursor_line);
    process_command(":comment", st, running);
    ASSERT_EQ(std::string("//int b;"), st.lines[1]);
    process_command(":guard", st, running);
    // The guard comes from the path as given (here an absolute one).
    ASSERT_TRUE(st.lines[0].rfind("#ifndef ", 0) == 0);
    ASSERT_TRUE(st.lines[0].size() > 9 && st.lines[0].compare(st.lines[0].size() - 9, 9, "MISSING_H") == 0);
    process_command(":nonsense", st, running);  // reported, nothing changes
    process_command("", st, running);            // an empty line is inserted, not read out of bounds
    process_command(":w", st, running);
    EditorState back;
    back.file_path = st.file_path;
    load_file(back);
    ASSERT_TRUE(back.lines == st.lines);
    editor_loop(st);  // CI mode: returns at once
    process_command(":q", st, running);
    ASSERT_TRUE(!running);
    fs::remove_all(dir, ec);
    return true;
}

bool CliEditor_ModelDemoWithoutShell() {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "haba_cli_demo_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    quanta_config.clear();
    EditorState st;
    st.ci_mode = true;
    st.lines = {"// TODO: explain the loop", "int x = 0;"};
    run_model_demo(st);  // no model configured: the stub answers
    ASSERT_EQ(std::string("// DONE: explain the loop // Completed: explain the loop"), st.lines[0]);
    run_model_demo(st);  // nothing left
    ASSERT_EQ(std::string("// DONE: explain the loop // Completed: explain the loop"), st.lines[0]);
#ifndef _WIN32
    // A fake llama-cli: echoes the prompt argument the way llama-cli prints it.
    fs::path fake = dir / "llama-cli";
    std::ofstream(fake) << "#!/bin/sh\nwhile [ $# -gt 0 ]; do if [ \"$1\" = -p ]; then shift; printf '> %s\\nanswer for %s\\nExiting...\\n' \"$1\" \"$1\"; fi; shift; done\n";
    chmod(fake.c_str(), 0755);
    std::ofstream(dir / ".quanta") << "# local model\nmodel.llama_cli_path=" << fake.string() << "\nengine.model_path=m.gguf\n";
    fs::path cwd = fs::current_path();
    fs::current_path(dir);
    load_quanta_config();
    fs::current_path(cwd);
    ASSERT_EQ(fake.string(), quanta_config["model.llama_cli_path"]);
    ASSERT_EQ(std::string("answer for tidy up"), call_quanta_model("tidy up"));
    // Text from the document is one argument, never shell code.
    fs::path marker = dir / "pwned";
    std::string hostile = "x\"; touch " + marker.string() + "; echo \"$(touch " + marker.string() + ")";
    std::string reply = call_quanta_model(hostile);
    ASSERT_TRUE(!fs::exists(marker));
    ASSERT_EQ("answer for " + hostile, reply);
#endif
    quanta_config.clear();
    fs::remove_all(dir, ec);
    return true;
}

bool StringUtils_JsonEscapingRoundTrip() {
    std::string raw = "quote \" backslash \\ newline \n tab \t cr \r";
    std::string esc = StringUtils::escapeJson(raw);
    ASSERT_TRUE(esc.find('\n') == std::string::npos);
    ASSERT_TRUE(esc.find("\\\"") != std::string::npos);
    ASSERT_EQ(raw, StringUtils::unescapeJson(esc));
    ASSERT_EQ(std::string("plain"), StringUtils::escapeJson("plain"));
    ASSERT_EQ(std::string("a/b"), StringUtils::unescapeJson("a\\/b"));
    return true;
}

struct CliLogicRegistrar {
    CliLogicRegistrar() {
        add_test_case("CliLogicTest_ToggleComment", CliLogicTest_ToggleComment);
        add_test_case("CliLogicTest_GenerateGuardSymbol", CliLogicTest_GenerateGuardSymbol);
        add_test_case("CliEditor_CommandsLoadSave", CliEditor_CommandsLoadSave);
        add_test_case("CliEditor_ModelDemoWithoutShell", CliEditor_ModelDemoWithoutShell);
        add_test_case("StringUtils_JsonEscapingRoundTrip", StringUtils_JsonEscapingRoundTrip);
    }
};

static CliLogicRegistrar cli_logic_registrar;
