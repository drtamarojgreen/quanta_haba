"""
linter.py - the JavaScript linter of the Python editor's script layer (Tools ▸ Lint Script).

Rules (one Tk text tag each): use_of_var, use_of_double_equals (== / != outside // comments),
long_line (over 80 characters), many_parameters (functions with more than 5), trailing_whitespace
and missing_semicolon. analyze_javascript_line() is pure and works without Tk; lint_javascript_text()
applies the tags to a Tk Text widget (any object with tag_remove/get/tag_add).
"""
import re

LINT_TAGS = ("trailing_whitespace", "missing_semicolon", "use_of_var", "use_of_double_equals", "long_line",
             "many_parameters")


def analyze_javascript_line(line, i):
    """
    Analyzes a single line of JavaScript for linting issues.
    Exposed for headless testing.
    """
    issues = []
    line_num = i + 1

    if len(line) > 80:
        issues.append(("long_line", f"{line_num}.0", f"{line_num}.{len(line)}"))

    match = re.search(r'(\s+)$', line)
    if match:
        start_pos = match.start(1)
        issues.append(("trailing_whitespace", f"{line_num}.{start_pos}", f"{line_num}.{len(line)}"))

    for match in re.finditer(r'\bvar\b', line):
        issues.append(("use_of_var", f"{line_num}.{match.start()}", f"{line_num}.{match.end()}"))

    comment_pos = line.find('//')
    for match in re.finditer(r'==|!=', line):
        if comment_pos != -1 and match.start() > comment_pos:
            continue
        issues.append(("use_of_double_equals", f"{line_num}.{match.start()}", f"{line_num}.{match.end()}"))

    match = re.search(r'function\s*\w*\s*\(([^)]*)\)', line)
    if match:
        params = match.group(1).split(',')
        if len(params) > 5:
            issues.append(("many_parameters", f"{line_num}.{match.start()}", f"{line_num}.{match.end()}"))

    stripped_line = line.strip()
    if stripped_line and not stripped_line.startswith(("//", "/*")) and not stripped_line.endswith(("{", "}", ";", ",")):
        issues.append(("missing_semicolon", f"{line_num}.{len(stripped_line)-1}", f"{line_num}.{len(stripped_line)}"))

    return issues

def lint_javascript_text(script_text_widget):
    """
    Performs linting on the given script text widget for JavaScript code.
    """
    # Clear existing tags
    for tag in LINT_TAGS:
        script_text_widget.tag_remove(tag, "1.0", "end")

    lines = script_text_widget.get("1.0", "end").splitlines()
    for i, line in enumerate(lines):
        issues = analyze_javascript_line(line, i)
        for tag, start, end in issues:
            script_text_widget.tag_add(tag, start, end)


# Older name of lint_javascript_text (the ESLint runner it once named was never wired into the editor).
lint_javascript = lint_javascript_text
