# MIDI regression fixtures

These user-provided files are reference recordings for Neural regression checks. A recording set may use the legacy names `<piece>_LEFT.mid`, `<piece>_RIGHT.mid`, and `<piece>_FULL.mid`, or versioned names `<piece>_LEFT_<take>.mid`, `<piece>_RIGHT_<take>.mid`, and `<piece>_FULL_<take>.mid`.

| Piece / take | LEFT | RIGHT | FULL |
|---|---|---|---|
| `Chorinho` 1 | `Chorinho_LEFT_1.mid` | `Chorinho_RIGHT_1.mid` | `Chorinho_FULL_1.mid` |
| `Chorinho` 2 | `Chorinho_LEFT_2.mid` | `Chorinho_RIGHT_2.mid` | `Chorinho_FULL_2.mid` |
| `Chorinho` 3 | `Chorinho_LEFT_3.mid` | `Chorinho_RIGHT_3.mid` | `Chorinho_FULL_3.mid` |
| `Chorinho` 4 | `Chorinho_LEFT_4.mid` | `Chorinho_RIGHT_4.mid` | `Chorinho_FULL_4.mid` |
| `Bach_preludio` (legacy) | `Bach_preludio_LEFT.mid` | `Bach_preludio_RIGHT.mid` | `Bach_preludio_FULL.mid` |

The C++ regression retains a cross-take check trained on `Chorinho_LEFT_1`, `Chorinho_RIGHT_2`, and `Chorinho_FULL_3`, then plays `Chorinho_FULL_4`. It also tests all 16 pairings of `LEFT_1`–`LEFT_4` with `RIGHT_1`–`RIGHT_4`: each model is trained with the selected pair and `FULL_2`, then evaluated on held-out `FULL_3`. `LEFT_3` and `RIGHT_3` derive the reference hand assignments for evaluation only; they are not added to any tested model.

For a DAW regression run, acquire one LEFT, one RIGHT, and one FULL template, train the model, then play a related FULL take through Neural. Check hand routing and note preservation on both output channels. Repeat with Global Search enabled and disabled; record any changed fixture, plug-in parameters, or output MIDI with the test result.

The Python fixture check validates naming and Standard MIDI File structure. The C++ regression drives the production training and matcher code offline; end-to-end output routing still requires a DAW because the repository has no offline host/router harness.
