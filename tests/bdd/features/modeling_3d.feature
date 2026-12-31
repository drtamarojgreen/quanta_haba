@editor @modeling
Feature: Selecting and editing objects in the 3D editor
  Objects are selected with clicks (Shift/Ctrl add), a box drag on empty space or Ctrl+A, and
  actions apply to the whole selection. A right click asks for the item menu; a right drag
  orbits the camera. The cursor's position on the ground grid is shown in the viewport.

  Background:
    Given a 3D scene with a "Sphere" at x 0 and a "Cube" at x 2.5 in a 320 by 240 viewport

  Scenario: Click selects one object, Ctrl+click adds another
    When I click the "Sphere"
    And I Ctrl+click the "Cube"
    Then 2 objects are selected
    And the active object is the "Cube"

  Scenario: Ctrl+click on a selected object removes it
    When I click the "Sphere"
    And I Ctrl+click the "Cube"
    And I Ctrl+click the "Cube"
    Then 1 object is selected
    And the active object is the "Sphere"

  Scenario: Box selection on empty space
    When I drag a box from 1,1 to 319,239
    Then 2 objects are selected

  Scenario: Clicking empty space clears the selection
    When I click the "Sphere"
    And I click empty space at 2,2
    Then 0 objects are selected

  Scenario: Dragging one selected object moves the whole selection
    When I select all objects
    And I drag the "Sphere" 25 pixels to the right
    Then the "Sphere" and the "Cube" moved by the same amount
    And the status reads "Moved 2 objects"

  Scenario: Duplicate and delete act on the selection
    When I select all objects
    And I duplicate the selection
    Then the scene has 4 objects
    And 2 objects are selected
    When I delete the selection
    Then the scene has 2 objects
    And the status reads "Deleted 2 objects"

  Scenario: Right click on an object asks for its item menu
    When I right-click the "Cube"
    Then the item menu is requested for the "Cube"
    And the active object is the "Cube"

  Scenario: Right click on empty space keeps the selection
    When I click the "Sphere"
    And I right-click empty space at 2,2
    Then the item menu is requested for empty space
    And the active object is the "Sphere"

  Scenario: Right drag orbits instead of opening a menu
    When I right-drag from 100,100 to 150,120
    Then no item menu is requested
    And the camera has moved

  Scenario Outline: The grid location under the cursor
    When I hover the ground point x <x> z <z>
    Then the grid location is x <x> z <z> within 0.1
    And the location readout starts with "X "

    Examples:
      | x    | z    |
      | 0    | 0    |
      | 1    | -0.5 |
      | -1.5 | 1    |

  Scenario: Sculpting one stroke is one undo step
    Given the editor is in sculpt mode
    When I sculpt a stroke across the "Sphere"
    Then the status mentions "Sculpted with Draw"
    And undoing once restores the mesh
