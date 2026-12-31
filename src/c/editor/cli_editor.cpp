#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <iomanip>
#include <algorithm>
#include <cctype>
#include <limits>
#include <chrono>
#include <map>
#include <cstdio>
#include <array>
#include <memory>
#include <sstream>
#include "WorkspaceManager.h"
#include "HabaParser.h"
#include "html_generator.h"
#include "EditorLogic.h"
#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

// Configuration storage
std::map<std::string, std::string> quanta_config;

void load_quanta_config() {
    std::ifstream file(".quanta");
    if (!file.is_open()) return;
    std::string line;
    while (std::getline(file, line)) {
        if (line.empty() || line[0] == '#') continue;
        size_t pos = line.find('=');
        if (pos != std::string::npos) {
            std::string key = line.substr(0, pos);
            std::string value = line.substr(pos + 1);
            // Trim
            key.erase(key.find_last_not_of(" \t\r\n") + 1);
            value.erase(0, value.find_first_not_of(" \t\r\n"));
            quanta_config[key] = value;
        }
    }
}

class PerformanceTimer {
    std::chrono::time_point<std::chrono::high_resolution_clock> start;
    std::string name;
public:
    PerformanceTimer(std::string n) : name(n), start(std::chrono::high_resolution_clock::now()) {}
    ~PerformanceTimer() {
        auto end = std::chrono::high_resolution_clock::now();
        std::chrono::duration<double> diff = end - start;
        WorkspaceManager::logActivity("Performance [" + name + "]: " + std::to_string(diff.count()) + "s");
    }
};

void print_usage() {
    std::cout << "Usage: cli_editor <file_path> [--ci] [--export-html]" << std::endl;
}

void display_file(const EditorState& state) {
    if (state.ci_mode) return;
    const std::string red_bg = "\033[41m";
    const std::string reset_color = "\033[0m";

    std::cout << "\033[2J\033[H";  // clear the terminal (no shell)
    std::cout << "--- Haba CLI Editor ---" << std::endl;
    std::cout << "File: " << state.file_path << std::endl;
    std::cout << "-----------------------" << std::endl;
    for (int i = 0; i < state.lines.size(); ++i) {
        std::string line_to_display = state.lines[i];
        size_t last_char = line_to_display.find_last_not_of(" \t");
        if (last_char != std::string::npos && last_char < line_to_display.length() - 1) {
            line_to_display.insert(last_char + 1, red_bg);
            line_to_display += reset_color;
        }

        if (i == state.cursor_line) {
            std::cout << std::setw(4) << std::right << i + 1 << " > " << line_to_display << std::endl;
        } else {
            std::cout << std::setw(4) << std::right << i + 1 << " | " << line_to_display << std::endl;
        }
    }
    std::cout << "-----------------------" << std::endl;
    std::cout << "Commands:" << std::endl;
    std::cout << "  :q        - Quit the editor" << std::endl;
    std::cout << "  :w        - Write (save) the file" << std::endl;
    std::cout << "  :n / :p   - Navigate down / up" << std::endl;
    std::cout << "  :comment  - Toggle comment on the current line" << std::endl;
    std::cout << "  :guard    - Add include guards (for .h/.hpp files)" << std::endl;
    std::cout << "  :demo     - Run the Quanta model demo on TODOs" << std::endl;
    std::cout << "  (any other text) - Insert line below cursor" << std::endl;
}

void save_file(const EditorState& state) {
    std::ofstream outfile(state.file_path);
    for (const auto& l : state.lines) {
        outfile << l << std::endl;
    }
    outfile.close();
    std::cout << "File saved." << std::endl;
}


// Runs a program and returns its standard output. POSIX: no shell, so text from the document
// (the TODO task) is one argument and cannot run commands. Windows: _popen with quoted arguments.
std::string run_program(const std::vector<std::string>& args) {
    std::string result;
#ifndef _WIN32
    int fds[2];
    if (pipe(fds) != 0) return result;
    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return result; }
    if (pid == 0) {
        close(fds[0]);
        dup2(fds[1], 1);
        FILE* devnull = std::fopen("/dev/null", "w");
        if (devnull) dup2(fileno(devnull), 2);
        std::vector<char*> argv;
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    close(fds[1]);
    char buffer[256];
    ssize_t n;
    while ((n = read(fds[0], buffer, sizeof buffer)) > 0) result.append(buffer, static_cast<size_t>(n));
    close(fds[0]);
    int status = 0;
    waitpid(pid, &status, 0);
#else
    std::string cmd;
    for (const auto& a : args) {
        std::string q;
        for (char c : a) q += c == '"' ? std::string("\\\"") : std::string(1, c);
        cmd += (cmd.empty() ? "\"" : " \"") + q + "\"";
    }
    cmd += " 2>NUL";
    std::unique_ptr<FILE, decltype(&_pclose)> pipe(_popen(cmd.c_str(), "r"), _pclose);
    std::array<char, 256> buffer;
    if (pipe)
        while (fgets(buffer.data(), static_cast<int>(buffer.size()), pipe.get()) != nullptr) result += buffer.data();
#endif
    return result;
}

/**
 * @brief Simulates a call to the Quanta model.
 * @param task The task description to send to the model.
 * @return A model response.
 */
std::string call_quanta_model(const std::string& task) {
    if (quanta_config.count("model.llama_cli_path") && quanta_config.count("engine.model_path")) {
        std::string llama_path = quanta_config["model.llama_cli_path"];
        std::string model_path = quanta_config["engine.model_path"];
        
        std::vector<std::string> args = {llama_path, "-m", model_path, "-p", task, "-n", "128", "--temp", "0",
                                         "--no-display-prompt", "--log-disable", "--simple-io", "--single-turn",
                                         "--no-show-timings"};
        std::string result = run_program(args);

        if (!result.empty()) {
            // Cleanup output
            std::string prompt_marker = "> " + task;
            size_t start_pos = result.find(prompt_marker);
            if (start_pos != std::string::npos) {
                result = result.substr(start_pos + prompt_marker.length());
            }
            
            size_t exit_pos = result.find("Exiting...");
            if (exit_pos != std::string::npos) {
                result = result.substr(0, exit_pos);
            }
            
            // Trim
            result.erase(0, result.find_first_not_of(" \t\r\n"));
            result.erase(result.find_last_not_of(" \t\r\n") + 1);
            
            if (!result.empty()) return result;
        }
    }

    std::cout << "  > Model processing task: '" << task << "'" << std::endl;
    // In a real scenario, this would involve a complex operation.
    // Here, we just return a fixed, stubbed response.
    return "Completed: " + task;
}

/**
 * @brief Runs the model demo on the currently loaded lines.
 * @param state The current editor state.
 */
void run_model_demo(EditorState& state) {
    std::cout << "--- Running Quanta Model Demo ---" << std::endl;
    bool task_found = false;
    for (size_t i = 0; i < state.lines.size(); ++i) {
        std::string& line = state.lines[i];
        size_t todo_pos = line.find("TODO:");
        if (todo_pos != std::string::npos) {
            task_found = true;
            std::string task = line.substr(todo_pos + 5);
            task.erase(0, task.find_first_not_of(" \t")); // Trim whitespace

            std::string model_response = call_quanta_model(task);

            line.replace(todo_pos, 5, "DONE:");
            line += " // " + model_response;
        }
    }

    if (task_found) {
        std::cout << "--- Model Demo Finished ---" << std::endl;
    } else {
        std::cout << "No 'TODO:' tasks found to process." << std::endl;
    }

    // Pause to allow user to see the output (not in CI mode, which never reads the terminal)
    if (!state.ci_mode) {
        std::cout << "Press Enter to continue..." << std::endl;
        std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    }
}

void process_command(const std::string& command, EditorState& state, bool& running) {
    if (!command.empty() && command[0] == ':') {
        std::string cmd = command.substr(1);
        if (cmd == "q") {
            running = false;
        } else if (cmd == "w") {
            save_file(state);
        } else if (cmd == "n") {
            if (state.cursor_line < state.lines.size() - 1) {
                state.cursor_line++;
            }
        } else if (cmd == "p") {
            if (state.cursor_line > 0) {
                state.cursor_line--;
            }
        } else if (cmd == "comment") {
            toggle_comment(state);
        } else if (cmd == "guard") {
            add_include_guard(state);
        } else if (cmd == "demo") {
            run_model_demo(state);
        } else {
            std::cout << "Unknown command: " << cmd << std::endl;
        }
    } else {
        if (state.cursor_line >= 0 && state.cursor_line < state.lines.size()) {
            state.lines.insert(state.lines.begin() + state.cursor_line + 1, command);
            state.cursor_line++;
        } else {
            state.lines.push_back(command);
            state.cursor_line = state.lines.size() - 1;
        }
    }
}

void editor_loop(EditorState& state) {
    if (state.ci_mode) {
        WorkspaceManager::logActivity("CI Mode: Skipping interactive loop.");
        return;
    }
    bool running = true;
    std::string command;

    while (running) {
        display_file(state);
        std::cout << "> ";
        std::getline(std::cin, command);
        process_command(command, state, running);
        WorkspaceManager::saveSession(state.file_path, state.cursor_line);
    }
}

void load_file(EditorState& state) {
    std::ifstream file(state.file_path);
    if (file.is_open()) {
        std::string line;
        while (std::getline(file, line)) {
            state.lines.push_back(line);
        }
        file.close();
    } else {
        std::cout << "File not found. A new file will be created." << std::endl;
    }
}

#ifndef TESTING
int main(int argc, char *argv[]) {
    if (argc < 2) {
        print_usage();
        return 1;
    }

    PerformanceTimer totalTimer("Total Execution");
    load_quanta_config();
    EditorState state;
    state.file_path = argv[1];
    bool export_html = false;

    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--ci") state.ci_mode = true;
        if (arg == "--export-html") export_html = true;
    }

    load_file(state);

    if (export_html) {
        PerformanceTimer exportTimer("HTML Export");
        HabaParser parser;
        std::string full_content;
        for (const auto& l : state.lines) full_content += l + "\n";
        HabaData data = parser.parse(full_content);
        std::string html = generateHtml(data);
        std::ofstream outFile(state.file_path + ".html");
        outFile << html;
        std::cout << "Exported to " << state.file_path << ".html" << std::endl;
    }

    editor_loop(state);

    return 0;
}
#endif
