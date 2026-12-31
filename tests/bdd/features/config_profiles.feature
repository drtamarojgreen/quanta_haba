@config @regression
Feature: OAuth profile storage
  Profiles are stored as JSON in haba/oauth_profiles.json. Values must survive any characters.

  Background:
    Given an empty profile store

  Scenario Outline: Values that need escaping are stored and read back unchanged
    When the profile "Test" is saved with client id "<client id>"
    Then reading the store again gives client id "<client id>" for "Test"

    Examples:
      | client id             |
      | plain-id              |
      | with "quotes"         |
      | back\\slash C:\\path  |
      | braces {and} [arrays] |
      | unicode é 日本         |

  Scenario: Deleting a profile
    When the profile "One" is saved with client id "1"
    And the profile "Two" is saved with client id "2"
    And the profile "One" is deleted
    Then the store lists only "Two"
