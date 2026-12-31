@settings
Feature: Themes, languages and shared settings
  Both editors share ~/.quanta_haba/settings.json and the translation catalogs in src/p/locales.

  Scenario Outline: The interface speaks the chosen language
    Given the interface language is <language>
    Then "Select All" is shown as "<text>"

    Examples:
      | language | text             |
      | en       | Select All       |
      | es       | Seleccionar todo |
      | fr       | Tout sélectionner |
      | de       | Alles auswählen  |
      | ja       | すべて選択       |

  Scenario: Placeholders are filled in every language
    Given the interface language is de
    Then "{count} objects selected" with count 3 is shown as "3 Objekte ausgewählt"

  Scenario: Settings are saved without losing keys written by other tools
    Given a settings file containing:
      """
      {"theme": "greenhouse", "language": "en", "python_only": 42}
      """
    When the theme is set to "dark" and the language to "fr" and saved
    Then reading the settings again gives theme "dark" and language "fr"
    And the settings file still contains "python_only"

  Scenario: Unknown values fall back to the defaults
    Given a settings file containing:
      """
      {"theme": "no-such-theme", "language": "xx"}
      """
    When the settings are loaded
    Then the theme is the default theme
    And the language is a supported language

  Scenario: Every theme defines the same colour roles
    Then every theme defines the roles of the default theme
