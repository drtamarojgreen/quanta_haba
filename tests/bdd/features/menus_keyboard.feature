@ui
Feature: Using the menu bar from the keyboard
  The editor's own toolkit draws the menu bar (tested headlessly). F10 or Alt+letter opens a
  menu, Tab and Shift+Tab move between menus, Enter runs the item and returns the focus.

  Background:
    Given a window with the menus:
      | menu | items     |
      | File | New, Open |
      | Edit | Undo      |
      | View | Zoom      |
    And the keyboard focus is in the text field

  Scenario: F10 opens the first menu
    When I press F10
    Then the "File" menu is open
    And the menu bar has the keyboard focus

  Scenario: Tab and Shift+Tab move between menus and wrap around
    When I press F10
    And I press Tab
    Then the "Edit" menu is open
    When I press Tab
    And I press Tab
    Then the "File" menu is open
    When I press Shift+Tab
    Then the "View" menu is open

  Scenario: Enter runs the highlighted item and gives the focus back
    When I press F10
    And I press Down
    And I press Enter
    Then the menu item "Open" has run
    And no menu is open
    And the text field has the keyboard focus

  Scenario: Alt and the first letter open a menu directly
    When I press Alt+E
    Then the "Edit" menu is open

  Scenario: Escape returns to the bar, a second Escape leaves it
    When I press F10
    And I press Escape
    Then no menu is open
    And the menu bar has the keyboard focus
    When I press Escape
    Then the text field has the keyboard focus
