@parser
Feature: Script analysis for the outline and TODO panels
  The editors list functions/classes of the script layer and collect TODO items.

  Scenario: Symbols and TODOs in a script
    Given the script:
      """
      function first() {}
      class Second {}
      // TODO: write the tests
      let third = () => 1;
      // TODO: ship it
      """
    When the script is analysed
    Then the symbol "first" is found as a "function"
    And the symbol "Second" is found as a "class"
    And there are 2 TODO items
    And TODO 1 reads "write the tests" on line 3
    And TODO 2 reads "ship it" on line 5

  Scenario: A script without TODOs
    Given the script:
      """
      function clean() { return 1; }
      """
    When the script is analysed
    Then there are 0 TODO items
