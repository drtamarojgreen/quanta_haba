@graphics
Feature: Binary .habab graphics documents
  Graphics documents are saved in a chunked binary format with a signature and CRC-32 checks,
  so damaged files are rejected instead of being loaded half-way.

  Scenario Outline: Every document kind survives a save and load
    Given a new <kind> document
    When the document is saved and loaded again
    Then the loaded document is a <kind> document

    Examples:
      | kind         |
      | 2D           |
      | 3D           |
      | 2D animation |
      | 3D animation |

  Scenario: Objects, transforms and keyframes are kept
    Given a new 3D animation document
    And an "Ico Sphere" named "Ball" at x 1.5
    And a "Cube" named "Box" at x -2
    And "Ball" has a key on x of 3 at frame 10
    When the document is saved and loaded again
    Then the loaded document has 2 objects
    And "Ball" in the loaded document is at x 1.5
    And "Ball" in the loaded document has x 3 at frame 10

  Scenario: The file starts with the habab signature
    Given a new 3D document
    When the document is saved
    Then the file starts with the habab signature

  Scenario Outline: Damaged files are rejected
    Given a new 3D document
    And a "Torus" named "Ring" at x 0
    When the document is saved
    And the saved file is <damage>
    Then loading the file fails

    Examples:
      | damage                 |
      | corrupted in the middle |
      | truncated to two thirds |
      | emptied                |

  Scenario: Undo and redo restore the document
    Given a new 3D document
    And a "Cube" named "Box" at x 0
    When "Box" is moved to x 4 with undo
    And the last change is undone
    Then "Box" is at x 0
    When the last change is redone
    Then "Box" is at x 4
