(() => {
  const inputSelect = document.getElementById("midiInSelect");
  const outputSelect = document.getElementById("midiOutSelect");
  let midiAccessPromise;
  let midiAccess;
  let attachedMidiInput;

  function showUnavailable(select, label, error) {
    const option = new Option(
      error ? `${label}: ${error.message || error.name}` : `No ${label.toLowerCase()} devices`,
      ""
    );
    select.replaceChildren(option);
    select.disabled = true;
  }

  function populateSelect(select, ports, label, onSelect) {
    const previousId = select.value;
    const options = Array.from(ports.values());
    select.replaceChildren(new Option(`Select ${label.toLowerCase()}`, ""));

    for (const port of options) {
      select.appendChild(new Option(port.name || port.manufacturer || label, port.id));
    }

    if (options.length === 0) {
      showUnavailable(select, label);
      onSelect(null);
      return;
    }

    const selectedPort = options.find((port) => port.id === previousId) || options[0];
    select.value = selectedPort.id;
    select.disabled = false;
    select.onchange = () => {
      onSelect(options.find((port) => port.id === select.value) || null);
    };
    onSelect(selectedPort);
  }

  function refreshMidiDevices() {
    if (!midiAccess) return;

    const wam = window.IntelliSplit_WAM;
    populateSelect(inputSelect, midiAccess.inputs, "MIDI input", (port) => {
      if (wam && port && attachedMidiInput !== port) {
        wam.midiIn = port;
        attachedMidiInput = port;
      }
    });
    populateSelect(outputSelect, midiAccess.outputs, "MIDI output", (port) => {
      if (wam) wam.midiOut = port;
    });
  }

  function requestMidiAccess() {
    if (midiAccessPromise) return midiAccessPromise;

    if (!navigator.requestMIDIAccess) {
      const error = new Error("Web MIDI is not supported by this browser");
      showUnavailable(inputSelect, "MIDI input", error);
      showUnavailable(outputSelect, "MIDI output", error);
      return Promise.reject(error);
    }

    try {
      midiAccessPromise = navigator.requestMIDIAccess().then(
        (access) => {
          midiAccess = access;
          midiAccess.onstatechange = refreshMidiDevices;
          refreshMidiDevices();
          return access;
        },
        (error) => {
          midiAccessPromise = null;
          showUnavailable(inputSelect, "MIDI input", error);
          showUnavailable(outputSelect, "MIDI output", error);
          throw error;
        }
      );
    } catch (error) {
      showUnavailable(inputSelect, "MIDI input", error);
      showUnavailable(outputSelect, "MIDI output", error);
      return Promise.reject(error);
    }

    return midiAccessPromise;
  }

  const originalStartWebAudio = window.startWebAudio;
  window.startWebAudio = function (...args) {
    requestMidiAccess().catch((error) => {
      console.error("IntelliSplit MIDI access failed:", error);
    });
    return originalStartWebAudio.apply(this, args);
  };

  window.initMidiComboBox = () => {
    if (midiAccess) refreshMidiDevices();
  };
})();
