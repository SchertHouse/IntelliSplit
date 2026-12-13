#pragma once

#include "SplitAlgorithm.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace intellisplit
{
// Destinazione effettiva di una singola nota MIDI in uscita.
struct MidiOutputRoute
{
  std::uint8_t channel = 0; // Canale MIDI zero-based.
  MidiNote note = 0;        // Pitch inviato, già inclusa la trasposizione.
  bool active = false;      // Diventa false quando questa mano viene rilasciata.
};

// Instradamento scelto per un Note On: una mano, oppure entrambe.
struct MidiRoutingAssignment
{
  MidiOutputRoute left;
  MidiOutputRoute right;
};

// Registra le destinazioni dei Note On per inviare i Note Off corrispondenti.
// Tutti i metodi sono pensati per essere usati dal thread DSP, senza lock.
class MidiRoutingLedger
{
public:
  // Numero massimo di Note On simultanee della stessa nota/canale d'ingresso.
  static constexpr std::size_t kMaxAssignmentsPerInputNote = 64;

  // Alloca una sola volta la tabella fissa, evitando di appesantire lo stack DSP.
  MidiRoutingLedger()
    : mAssignments(std::make_unique<AssignmentStorage>())
  {
  }

  // Aggiunge in FIFO l'instradamento del Note On e aggiorna i conteggi per mano.
  // Restituisce false per canali non validi, route vuote o capacità esaurita.
  bool Record(int inputChannel, MidiNote inputNote, const MidiRoutingAssignment& assignment) noexcept
  {
    if (inputChannel < 0 || inputChannel >= kInputChannelCount ||
        (!assignment.left.active && !assignment.right.active))
      return false;

    const std::size_t channel = static_cast<std::size_t>(inputChannel);
    const std::size_t note = inputNote;
    std::uint32_t& count = mAssignmentCounts[channel][note];
    if (count >= kMaxAssignmentsPerInputNote)
      return false;

    const std::size_t tail =
      (mAssignmentHeads[channel][note] + count) % kMaxAssignmentsPerInputNote;
    (*mAssignments)[channel][note][tail] = assignment;
    ++count;

    // I conteggi servono a mostrare lo stato delle mani senza cercare nella coda.
    if (assignment.left.active)
      ++mLeftHeldNoteCounts[note];
    if (assignment.right.active)
      ++mRightHeldNoteCounts[note];
    if (assignment.left.active && assignment.right.active)
      ++mBothHeldNoteCounts[note];
    return true;
  }

  // Rimuove l'assegnazione più vecchia della nota d'ingresso e aggiorna i conteggi.
  // Se una mano era già stata rilasciata, il suo route inattivo non viene contato.
  bool Pop(int inputChannel, MidiNote inputNote, MidiRoutingAssignment& assignment) noexcept
  {
    if (inputChannel < 0 || inputChannel >= kInputChannelCount)
      return false;

    const std::size_t channel = static_cast<std::size_t>(inputChannel);
    const std::size_t note = inputNote;
    std::uint32_t& count = mAssignmentCounts[channel][note];
    if (count == 0)
      return false;

    const std::size_t head = mAssignmentHeads[channel][note];
    assignment = (*mAssignments)[channel][note][head];
    mAssignmentHeads[channel][note] = (head + 1) % kMaxAssignmentsPerInputNote;
    --count;
    if (assignment.left.active && mLeftHeldNoteCounts[note] > 0)
      --mLeftHeldNoteCounts[note];
    if (assignment.right.active && mRightHeldNoteCounts[note] > 0)
      --mRightHeldNoteCounts[note];
    if (assignment.left.active && assignment.right.active &&
        mBothHeldNoteCounts[note] > 0)
      --mBothHeldNoteCounts[note];
    return true;
  }

  // Indica se almeno un instradamento attivo della nota è assegnato alla mano sinistra.
  bool IsLeftHeld(MidiNote note) const noexcept
  {
    return mLeftHeldNoteCounts[note] > 0;
  }

  // Indica se almeno un instradamento attivo della nota è assegnato alla mano destra.
  bool IsRightHeld(MidiNote note) const noexcept
  {
    return mRightHeldNoteCounts[note] > 0;
  }

  // Indica se la nota è attiva contemporaneamente su entrambe le mani.
  bool IsBothHeld(MidiNote note) const noexcept
  {
    return mBothHeldNoteCounts[note] > 0;
  }

  // Verifica rapidamente se resta almeno una nota attiva su una delle mani.
  bool HasHeldNotes() const noexcept
  {
    return std::any_of(mLeftHeldNoteCounts.begin(), mLeftHeldNoteCounts.end(),
        [](std::uint32_t count) { return count > 0; }) ||
      std::any_of(mRightHeldNoteCounts.begin(), mRightHeldNoteCounts.end(),
        [](std::uint32_t count) { return count > 0; });
  }

  // Visita le assegnazioni ancora in coda, incluse quelle con un route già disattivato.
  // Non modifica la coda; utile per inviare Note Off prima di azzerare il ledger.
  template<typename Visitor>
  void ForEachPendingAssignment(Visitor&& visitor) const
  {
    for (std::size_t channel = 0; channel < kInputChannelCount; ++channel)
    {
      for (std::size_t note = 0; note < kMidiNoteCount; ++note)
      {
        const std::size_t count = mAssignmentCounts[channel][note];
        const std::size_t head = mAssignmentHeads[channel][note];
        for (std::size_t offset = 0; offset < count; ++offset)
        {
          visitor((*mAssignments)[channel][note]
            [(head + offset) % kMaxAssignmentsPerInputNote]);
        }
      }
    }
  }

  // Rilascia tutte le route della mano scelta, lasciando intatte le altre.
  // Le voci restano in FIFO per associare correttamente i successivi Note Off d'ingresso.
  template<typename Visitor>
  void ReleaseHand(bool leftHand, Visitor&& visitor)
  {
    for (std::size_t channel = 0; channel < kInputChannelCount; ++channel)
    {
      for (std::size_t note = 0; note < kMidiNoteCount; ++note)
      {
        const std::size_t count = mAssignmentCounts[channel][note];
        const std::size_t head = mAssignmentHeads[channel][note];
        for (std::size_t offset = 0; offset < count; ++offset)
        {
          MidiRoutingAssignment& assignment = (*mAssignments)[channel][note]
            [(head + offset) % kMaxAssignmentsPerInputNote];
          MidiOutputRoute& route = leftHand ? assignment.left : assignment.right;
          if (!route.active)
            continue;

          // Il conteggio "entrambe" scende una sola volta, al primo rilascio delle due mani.
          const bool wasBoth = assignment.left.active && assignment.right.active;
          visitor(static_cast<MidiNote>(note), route);
          route.active = false;
          auto& heldCounts = leftHand ? mLeftHeldNoteCounts : mRightHeldNoteCounts;
          if (heldCounts[note] > 0)
            --heldCounts[note];
          if (wasBoth && mBothHeldNoteCounts[note] > 0)
            --mBothHeldNoteCounts[note];
        }
      }
    }
  }

  // Svuota le code e azzera i conteggi dopo che il chiamante ha rilasciato le note attive.
  void Clear() noexcept
  {
    for (auto& channel : mAssignmentCounts)
      channel.fill(0);
    for (auto& channel : mAssignmentHeads)
      channel.fill(0);
    mLeftHeldNoteCounts.fill(0);
    mRightHeldNoteCounts.fill(0);
    mBothHeldNoteCounts.fill(0);
  }

private:
  static constexpr std::size_t kInputChannelCount = 16;

  // Coda circolare indipendente per ogni coppia canale/nota MIDI d'ingresso.
  using AssignmentStorage = std::array<
    std::array<std::array<MidiRoutingAssignment, kMaxAssignmentsPerInputNote>,
      kMidiNoteCount>,
    kInputChannelCount>;

  std::unique_ptr<AssignmentStorage> mAssignments; // Buffer allocato una volta fuori dal percorso MIDI.
  std::array<std::array<std::uint32_t, kMidiNoteCount>, kInputChannelCount>
    mAssignmentCounts{}; // Numero di voci valide per ogni coda.
  std::array<std::array<std::uint32_t, kMidiNoteCount>, kInputChannelCount>
    mAssignmentHeads{}; // Indice della prossima voce da rimuovere.
  std::array<std::uint32_t, kMidiNoteCount> mLeftHeldNoteCounts{};  // Note attive instradate a sinistra.
  std::array<std::uint32_t, kMidiNoteCount> mRightHeldNoteCounts{}; // Note attive instradate a destra.
  std::array<std::uint32_t, kMidiNoteCount> mBothHeldNoteCounts{};  // Note attive su entrambe le mani.
};
}
