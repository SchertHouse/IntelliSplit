#pragma once

#include "MidiTrainingCapture.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace intellisplit
{
struct NeuralSequenceNote
{
  std::uint64_t sampleTime = 0;
  std::uint64_t duration = 0;
  std::uint8_t channel = 0;
  std::uint8_t pitch = 0;
  std::uint8_t velocity = 0;
  TrainingHand hand = TrainingHand::Right;
};

struct NeuralSequenceModel
{
  std::vector<NeuralSequenceNote> targetNotes;
};

inline bool IsNeuralSequenceModel(const std::uint8_t* bytes, std::size_t size) noexcept
{
  static constexpr std::uint8_t kMagic[] = {'I', 'S', 'S', 'M'};
  return bytes && size >= sizeof(kMagic) &&
    std::memcmp(bytes, kMagic, sizeof(kMagic)) == 0;
}

inline bool SerializeNeuralSequenceModel(
  const NeuralSequenceModel& model,
  std::vector<std::uint8_t>& bytes)
{
  static constexpr std::uint8_t kMagic[] = {'I', 'S', 'S', 'M'};
  constexpr std::uint32_t kVersion = 1;
  if (model.targetNotes.size() > std::numeric_limits<std::uint32_t>::max())
    return false;

  bytes.clear();
  bytes.reserve(sizeof(kMagic) + sizeof(kVersion) + sizeof(std::uint32_t));
  const auto append = [&bytes](const void* data, std::size_t dataSize) {
    const auto* begin = static_cast<const std::uint8_t*>(data);
    bytes.insert(bytes.end(), begin, begin + dataSize);
  };

  append(kMagic, sizeof(kMagic));
  append(&kVersion, sizeof(kVersion));
  const std::uint32_t count = static_cast<std::uint32_t>(model.targetNotes.size());
  append(&count, sizeof(count));
  for (const NeuralSequenceNote& note : model.targetNotes)
  {
    append(&note.sampleTime, sizeof(note.sampleTime));
    append(&note.duration, sizeof(note.duration));
    append(&note.channel, sizeof(note.channel));
    append(&note.pitch, sizeof(note.pitch));
    append(&note.velocity, sizeof(note.velocity));
    const std::uint8_t hand = note.hand == TrainingHand::Left ? 1u : 0u;
    append(&hand, sizeof(hand));
  }
  return true;
}

inline bool DeserializeNeuralSequenceModel(
  const std::uint8_t* bytes,
  std::size_t size,
  NeuralSequenceModel& model,
  std::string& error)
{
  static constexpr std::uint8_t kMagic[] = {'I', 'S', 'S', 'M'};
  constexpr std::uint32_t kVersion = 1;
  constexpr std::size_t kNoteSize = sizeof(std::uint64_t) * 2 +
    sizeof(std::uint8_t) * 3 + sizeof(std::uint8_t);
  if (!IsNeuralSequenceModel(bytes, size) ||
      size < sizeof(kMagic) + sizeof(kVersion) + sizeof(std::uint32_t))
  {
    error = "The file is not an IntelliSplit sequence model.";
    return false;
  }

  std::size_t offset = sizeof(kMagic);
  std::uint32_t version = 0;
  std::uint32_t count = 0;
  const auto read = [bytes, &offset](void* destination, std::size_t readSize) {
    std::memcpy(destination, bytes + offset, readSize);
    offset += readSize;
  };
  read(&version, sizeof(version));
  read(&count, sizeof(count));
  if (version != kVersion)
  {
    error = "The sequence model version is unsupported.";
    return false;
  }
  if (count > 100000u ||
      size != sizeof(kMagic) + sizeof(version) + sizeof(count) +
        static_cast<std::size_t>(count) * kNoteSize)
  {
    error = "The sequence model has an invalid size.";
    return false;
  }

  model.targetNotes.clear();
  model.targetNotes.reserve(count);
  for (std::uint32_t index = 0; index < count; ++index)
  {
    NeuralSequenceNote note;
    read(&note.sampleTime, sizeof(note.sampleTime));
    read(&note.duration, sizeof(note.duration));
    read(&note.channel, sizeof(note.channel));
    read(&note.pitch, sizeof(note.pitch));
    read(&note.velocity, sizeof(note.velocity));
    std::uint8_t hand = 0;
    read(&hand, sizeof(hand));
    if (hand > 1u)
    {
      error = "The sequence model contains an invalid hand label.";
      return false;
    }
    note.hand = hand == 1u ? TrainingHand::Left : TrainingHand::Right;
    model.targetNotes.push_back(note);
  }
  error.clear();
  return true;
}
}
