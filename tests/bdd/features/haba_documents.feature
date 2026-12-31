@parser
Feature: Structured .haba documents
  A .haba file separates content, presentation, script and to-do layers. The parser reads
  the layers, pairs containers with styles by order and writes documents back unchanged.

  Scenario: Reading every layer of a document
    Given the .haba document:
      """
      <content_layer>
      Welcome
      Second line
      </content_layer>
      <presentation_layer>
          <containers>
              h1
              p
          </containers>
          <styles>
              color: '#357438'
              font-size: '14px'
          </styles>
      </presentation_layer>
      <script_layer>
      function greet() {}
      </script_layer>
      <to_do>
      1. Review
      </to_do>
      """
    When the document is parsed
    Then the content has 2 lines
    And the content starts with "Welcome"
    And the presentation items are:
      | container | style             |
      | h1        | color: '#357438'  |
      | p         | font-size: '14px' |
    And the script layer is "function greet() {}"
    And the to-do layer is "1. Review"

  Scenario: Missing layers are simply empty
    Given the .haba document:
      """
      <content_layer>Only content</content_layer>
      """
    When the document is parsed
    Then the content starts with "Only content"
    And there are 0 presentation items
    And the script layer is ""

  Scenario: A layer without a closing tag is ignored
    Given the .haba document:
      """
      <content_layer>Content but no closing tag
      """
    When the document is parsed
    Then the content is empty

  Scenario: Building and parsing again keeps every layer
    Given a document with content "Line A" and script "let a = 1;"
    And the document has the presentation item "h2" styled "color: '#ff0000'"
    When the document is built and parsed again
    Then the content starts with "Line A"
    And the script layer is "let a = 1;"
    And there are 1 presentation items

  Scenario: JSON export round trip
    Given a document with content "JSON \"quoted\" text" and script "run();"
    When the document is converted to JSON and back
    Then the JSON has the keys "content_layer", "presentation_layer" and "script_layer"
    And the content starts with "JSON \"quoted\" text"
    And the script layer is "run();"

  @regression
  Scenario Outline: Large presentations are parsed without running out of stack
    Given a generated document with <lines> styled lines
    When the document is parsed
    Then there are <lines> presentation items

    Examples:
      | lines |
      | 100   |
      | 2000  |
      | 40000 |

  Scenario: Exporting to HTML wraps the content in styled containers
    Given a document with content "Greenhouse Growth" and script "console.log('Sprout');"
    And the document has the presentation item "<section>" styled "{ padding: '10px' }"
    And the document has the presentation item "<article>" styled "{ margin: '5px' }"
    When the document is exported to HTML
    Then the HTML contains "<section class=\"haba-container-0\">"
    And the HTML contains "<article class=\"haba-container-1\">"
    And "<section" comes before "<article" in the HTML
    And the HTML contains "console.log('Sprout');"
