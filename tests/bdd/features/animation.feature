@graphics @animation
Feature: Keyframe animation and the timeline

  Scenario Outline: Linear interpolation between two keys
    Given a new 3D animation document
    And a "Cube" named "Box" at x 0
    And "Box" has a linear key on x of 0 at frame 0
    And "Box" has a linear key on x of 10 at frame 20
    Then "Box" has x <value> at frame <frame>

    Examples:
      | frame | value |
      | 0     | 0     |
      | 5     | 2.5   |
      | 10    | 5     |
      | 20    | 10    |

  Scenario: Playback loops over the frame range
    Given a new 3D animation document
    And the timeline runs from frame 0 to 9 at 10 fps with looping
    When playback starts at time 0
    And the clock advances to 1.05 seconds
    Then the current frame is 0 or later and below 10
    And the timeline is still playing

  Scenario: Playback without looping stops at the last frame
    Given a new 3D animation document
    And the timeline runs from frame 0 to 9 at 10 fps without looping
    When playback starts at time 0
    And the clock advances to 2 seconds
    Then the current frame is 9
    And the timeline is not playing

  Scenario: An invalid frame range is rejected
    Given a new 3D animation document
    When the timeline range is set from frame 20 to 10
    Then the range change is rejected
