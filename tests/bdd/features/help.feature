@help
Feature: Help topics
  Help ▸ Help Contents… (F1) shows the topics in src/p/help/<language>.json in every editor.
  Keyboard Shortcuts and Graphics Guide open the same window at their topic.

  Background:
    Given the help topics of the repository

  Scenario Outline: The help is translated with the same topics in every language
    Given the interface language is <language>
    Then the help has the same topics as the English help
    And the help topic "shortcuts" is titled "<title>"
    And the help names the menu item "Help Contents..." as the menu does

    Examples:
      | language | title                    |
      | en       | Keyboard shortcuts       |
      | es       | Atajos de teclado        |
      | fr       | Raccourcis clavier       |
      | de       | Tastenkürzel             |
      | ja       | キーボードショートカット |

  Scenario: The keyboard shortcuts topic lists the editor's shortcuts
    Given the interface language is en
    Then the help topic "shortcuts" mentions:
      | text         |
      | F1           |
      | Ctrl+N       |
      | Ctrl+O       |
      | Ctrl+S       |
      | Ctrl+Shift+S |
      | Ctrl+Z       |
      | Ctrl+A       |
      | Ctrl+D       |
      | F10          |

  Scenario: Searching finds topics containing every word
    Given the interface language is en
    When I search the help for "sculpt brush"
    Then the help topics found are "3D modeling and sculpting, Selecting objects and item menus, Keyboard shortcuts"
    When I search the help for "RIGHT CLICK"
    Then the help topics found are "Context editor: large text documents, Selecting objects and item menus"
    When I search the help for "no-such-words-anywhere"
    Then no help topics are found

  Scenario: Topics missing from a translation fall back to English
    Given a help folder with "en.json":
      """
      {"topics": [{"id": "a", "title": "Drawing", "body": "Pick a tool."},
                  {"id": "b", "title": "Sculpting", "body": "Drag with a brush."}]}
      """
    And the help folder also has "es.json":
      """
      {"topics": [{"id": "b", "title": "Escultura", "body": "Arrastre con un pincel."}]}
      """
    When the help is loaded in es
    Then the help topics found are "Escultura, Drawing"
    When the help is loaded in de
    Then the help topics found are "Drawing, Sculpting"
