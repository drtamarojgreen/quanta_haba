@editor @drawing
Feature: Drawing and selecting shapes in the 2D editor

  Background:
    Given an empty 2D canvas in a 640 by 400 viewport

  Scenario Outline: Drawing shapes with the tools
    When I draw with the <tool> tool from 100,100 to 200,160
    Then the canvas has 1 shape
    And the last shape is a <shape>

    Examples:
      | tool      | shape     |
      | Rectangle | Rectangle |
      | Ellipse   | Ellipse   |
      | Line      | Line      |
      | Pen       | Polyline  |

  Scenario: Shift+click builds a selection, a box adds with Ctrl
    Given rectangles drawn at:
      | x0  | y0  | x1  | y1  |
      | 60  | 60  | 120 | 110 |
      | 300 | 200 | 360 | 260 |
      | 450 | 60  | 500 | 100 |
    When I use the Select tool
    And I click the canvas at 90,85
    And I Shift+click the canvas at 330,230
    Then 2 shapes are selected
    When I drag a selection box from 440,50 to 510,110
    Then 1 shape is selected
    When I Ctrl+drag a selection box from 40,40 to 130,120
    Then 2 shapes are selected

  Scenario: Nudging and deleting a selection
    Given rectangles drawn at:
      | x0  | y0  | x1  | y1  |
      | 60  | 60  | 120 | 110 |
      | 300 | 200 | 360 | 260 |
    When I use the Select tool
    And I select all shapes
    And I nudge the selection 10 units to the right
    Then every selected shape moved 10 units to the right
    When I delete the selection
    Then the canvas has 0 shapes
    And the status reads "Deleted 2 shapes"

  Scenario: A locked layer cannot be drawn on
    Given the active layer is locked
    When I draw with the Rectangle tool from 100,100 to 200,160
    Then the canvas has 0 shapes
    And the status reads "Active layer is locked or hidden"

  Scenario: Right click on a shape asks for its item menu
    Given rectangles drawn at:
      | x0  | y0  | x1  | y1  |
      | 300 | 200 | 360 | 260 |
    When I right-click the canvas at 330,230
    Then the item menu is requested for a shape
    And 1 shape is selected

  Scenario: The canvas location readout
    When the zoom is 100%
    And I hover the canvas position 100,50
    Then the location readout is "X 100  Y 50"
