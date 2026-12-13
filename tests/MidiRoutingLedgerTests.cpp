#include "MidiRoutingLedger.h"

#include <cassert>

int main()
{
  using namespace intellisplit;

  MidiRoutingLedger ledger;
  MidiRoutingAssignment leftRoute;
  leftRoute.left = {2, 48, true};
  assert(ledger.Record(0, 60, leftRoute));
  assert(ledger.IsLeftHeld(60));
  assert(!ledger.IsRightHeld(60));

  MidiRoutingAssignment rightRoute;
  rightRoute.right = {5, 72, true};
  assert(ledger.Record(0, 60, rightRoute));
  assert(ledger.IsLeftHeld(60));
  assert(ledger.IsRightHeld(60));

  MidiRoutingAssignment bothRoute;
  bothRoute.left = {3, 59, true};
  bothRoute.right = {6, 71, true};
  assert(ledger.Record(1, 59, bothRoute));
  assert(ledger.IsBothHeld(59));

  MidiRoutingAssignment released;
  assert(ledger.Pop(0, 60, released));
  assert(released.left.active);
  assert(released.left.channel == 2);
  assert(released.left.note == 48);
  assert(!released.right.active);
  assert(!ledger.IsLeftHeld(60));
  assert(ledger.IsRightHeld(60));

  assert(ledger.Pop(0, 60, released));
  assert(released.right.active);
  assert(released.right.channel == 5);
  assert(released.right.note == 72);
  assert(!ledger.IsLeftHeld(60));
  assert(!ledger.IsRightHeld(60));

  assert(ledger.Pop(1, 59, released));
  assert(released.left.channel == 3);
  assert(released.right.channel == 6);
  assert(!ledger.IsBothHeld(59));
  assert(!ledger.HasHeldNotes());

  MidiRoutingLedger handReleaseLedger;
  assert(handReleaseLedger.Record(0, 70, bothRoute));
  assert(handReleaseLedger.Record(1, 72, leftRoute));
  std::size_t releasedLeftCount = 0;
  handReleaseLedger.ReleaseHand(true,
    [&releasedLeftCount](MidiNote inputNote, const MidiOutputRoute& route) {
      assert(route.active);
      if (inputNote == 70)
      {
        assert(route.channel == 3);
        assert(route.note == 59);
      }
      else
      {
        assert(inputNote == 72);
        assert(route.channel == 2);
        assert(route.note == 48);
      }
      ++releasedLeftCount;
    });
  assert(releasedLeftCount == 2);
  assert(!handReleaseLedger.IsLeftHeld(70));
  assert(handReleaseLedger.IsRightHeld(70));
  assert(!handReleaseLedger.IsBothHeld(70));
  assert(!handReleaseLedger.IsLeftHeld(72));

  assert(handReleaseLedger.Pop(0, 70, released));
  assert(!released.left.active);
  assert(released.right.active);
  assert(released.right.channel == 6);
  assert(released.right.note == 71);
  assert(handReleaseLedger.Pop(1, 72, released));
  assert(!released.left.active);
  assert(!handReleaseLedger.HasHeldNotes());

  MidiRoutingAssignment repeatedRoute;
  repeatedRoute.left = {1, 64, true};
  for (std::size_t i = 0; i < MidiRoutingLedger::kMaxAssignmentsPerInputNote; ++i)
    assert(ledger.Record(2, 64, repeatedRoute));
  assert(!ledger.Record(2, 64, repeatedRoute));
  assert(ledger.IsLeftHeld(64));
  for (std::size_t i = 0; i < MidiRoutingLedger::kMaxAssignmentsPerInputNote; ++i)
    assert(ledger.Pop(2, 64, released));
  assert(!ledger.IsLeftHeld(64));

  ledger.Clear();
  assert(!ledger.Pop(0, 60, released));
  assert(!ledger.HasHeldNotes());
}
