# MIDI regression fixtures

These user-provided files are the reference recordings for Neural regression checks. Keep each piece together as three files named `<piece>_LEFT.mid`, `<piece>_RIGHT.mid`, and `<piece>_FULL.mid`.

| Piece ID | LEFT | RIGHT | FULL |
|---|---|---|---|
| `Chorinho` | `Chorinho_LEFT.mid` | `Chorinho_RIGHT.mid` | `Chorinho_FULL.mid` |
| `Bach_preludio` | `Bach_preludio_LEFT.mid` | `Bach_preludio_RIGHT.mid` | `Bach_preludio_FULL.mid` |

For a DAW regression run, acquire the three templates in the indicated hand order, train the model, then play the matching FULL file through Neural. Check hand routing and note preservation on both output channels. Repeat with Global Search enabled and disabled; record any changed fixture, plugin parameters, or output MIDI with the test result.

The automated fixture test checks naming and Standard MIDI File structure. End-to-end routing still requires the DAW because the repository has no offline host/router harness.
