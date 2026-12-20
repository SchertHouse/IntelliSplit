(() => {
  const inputSelect = document.getElementById("midiInSelect");
  const outputSelect = document.getElementById("midiOutSelect");
  const startButton = document.getElementById("startWebAudioButton");
  let midiAccessPromise;
  let midiAccess;
  let attachedMidiInput;
  let audioStarting = false;
  let audioStarted = false;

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
      if (wam && audioStarted && port && attachedMidiInput !== port) {
        wam.midiIn = port;
        attachedMidiInput = port;
      }
    });
    populateSelect(outputSelect, midiAccess.outputs, "MIDI output", (port) => {
      if (wam && audioStarted) wam.midiOut = port;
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
  const originalConnectionsDone = window.connectionsDone;

  window.connectionsDone = function (...args) {
    audioStarting = false;
    audioStarted = true;
    const result = originalConnectionsDone.apply(this, args);
    startButton.textContent = "Stop web audio!";
    startButton.disabled = false;
    return result;
  };

  async function stopWebAudio() {
    const wam = window.IntelliSplit_WAM;
    if (!wam) return;

    startButton.disabled = true;
    audioStarted = false;
    // The Web UI's idle timer keeps sending ticks after the AudioContext closes.
    window.IntelliSplit_WAM = {sendMessage() {}};

    const input = attachedMidiInput;
    attachedMidiInput = null;
    if (input) input.onmidimessage = null;

    try {
      wam.disconnect();
    } catch (error) {
      console.error("IntelliSplit audio disconnect failed:", error);
    }

    try {
      wam.port.close();
    } catch (error) {
      console.error("IntelliSplit audio worklet port close failed:", error);
    }

    const closeOperations = [];
    if (input && typeof input.close === "function") {
      try {
        closeOperations.push(Promise.resolve(input.close()));
      } catch (error) {
        console.error("IntelliSplit MIDI input close failed:", error);
      }
    }

    if (wam.context && wam.context.state !== "closed") {
      try {
        closeOperations.push(Promise.resolve(wam.context.close()));
      } catch (error) {
        console.error("IntelliSplit audio context close failed:", error);
      }
    }

    const closeResults = await Promise.allSettled(closeOperations);
    for (const result of closeResults) {
      if (result.status === "rejected") {
        console.error("IntelliSplit audio shutdown failed:", result.reason);
      }
    }

    document.getElementById("wam").hidden = true;
    inputSelect.disabled = true;
    outputSelect.disabled = true;
    startButton.textContent = "Start web audio!";
    startButton.disabled = false;
  }

  window.startWebAudio = function (...args) {
    if (audioStarted) return stopWebAudio();
    if (audioStarting) return;

    audioStarting = true;
    startButton.disabled = true;
    requestMidiAccess().catch((error) => {
      console.error("IntelliSplit MIDI access failed:", error);
    });
    try {
      return originalStartWebAudio.apply(this, args);
    } catch (error) {
      audioStarting = false;
      startButton.disabled = false;
      throw error;
    }
  };

  window.initMidiComboBox = () => {
    if (midiAccess) refreshMidiDevices();
  };

  const mainPageLink = document.createElement("a");
  mainPageLink.id = "mainPageButton";
  mainPageLink.href = "../";
  mainPageLink.textContent = "Main page";
  mainPageLink.setAttribute("aria-label", "Return to the main page");
  document.getElementById("buttons").insertBefore(
    mainPageLink,
    document.getElementById("progress")
  );
})();
