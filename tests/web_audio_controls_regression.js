const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");

class FakeSelect {
  constructor() {
    this.options = [];
    this.value = "";
    this.disabled = true;
  }

  replaceChildren(...options) {
    this.options = options;
    this.value = options[0]?.value || "";
  }

  appendChild(option) {
    this.options.push(option);
  }
}

class FakeOption {
  constructor(text, value = text) {
    this.text = text;
    this.value = value;
  }
}

async function main() {
  const inputSelect = new FakeSelect();
  const outputSelect = new FakeSelect();
  const startButton = {textContent: "Start web audio!", disabled: false};
  const wamElement = {hidden: true};
  const progressElement = {};
  const buttons = {
    children: [],
    insertBefore(element, before) {
      this.children.splice(this.children.indexOf(before), 0, element);
    }
  };
  const input = {
    id: "input-1",
    name: "Fake MIDI input",
    closeCount: 0,
    close() {
      this.closeCount++;
      queueMicrotask(() => access.onstatechange?.());
      return Promise.resolve();
    }
  };
  const output = {id: "output-1", name: "Fake MIDI output"};
  const access = {
    inputs: new Map([[input.id, input]]),
    outputs: new Map([[output.id, output]]),
    onstatechange: null
  };
  const window = {
    IntelliSplit_WAM: null,
    startWebAudio() {},
    connectionsDone() {
      wamElement.hidden = false;
      startButton.disabled = true;
      this.initMidiComboBox();
    }
  };
  const document = {
    getElementById(id) {
      return {
        midiInSelect: inputSelect,
        midiOutSelect: outputSelect,
        startWebAudioButton: startButton,
        wam: wamElement,
        buttons
      }[id] || (id === "progress" ? progressElement : null);
    },
    createElement() {
      return {
        setAttribute(name, value) {
          this[name] = value;
        }
      };
    }
  };
  const context = vm.createContext({
    document,
    navigator: {requestMIDIAccess: () => Promise.resolve(access)},
    window,
    Option: FakeOption,
    console,
    Promise,
    Error,
    Array
  });

  vm.runInContext(
    fs.readFileSync(path.join(__dirname, "../web/intellisplit-midi.js"), "utf8"),
    context
  );
  const homeLink = buttons.children[0];
  assert.equal(homeLink.href, "../");
  assert.equal(homeLink.textContent, "Main page");

  window.startWebAudio();
  assert.equal(startButton.disabled, true);
  await new Promise((resolve) => setImmediate(resolve));

  let audioContextCloseCount = 0;
  let disconnectCount = 0;
  let workletPortCloseCount = 0;
  const audioContext = {
    state: "running",
    close() {
      audioContextCloseCount++;
      this.state = "closed";
      return Promise.resolve();
    }
  };
  window.IntelliSplit_WAM = {
    context: audioContext,
    port: {close: () => workletPortCloseCount++},
    disconnect: () => disconnectCount++,
    sendMessage() {
      throw new Error("The stopped worklet must not receive messages");
    },
    set midiIn(port) {
      this._midiIn = port;
      port.onmidimessage = () => {};
    }
  };
  window.connectionsDone();
  assert.equal(startButton.textContent, "Stop web audio!");
  assert.equal(startButton.disabled, false);
  assert.equal(wamElement.hidden, false);
  assert.equal(inputSelect.disabled, false);
  assert.equal(typeof input.onmidimessage, "function");

  await window.startWebAudio();
  await new Promise((resolve) => setImmediate(resolve));
  assert.equal(audioContextCloseCount, 1);
  assert.equal(disconnectCount, 1);
  assert.equal(workletPortCloseCount, 1);
  assert.equal(input.closeCount, 1);
  assert.equal(typeof window.IntelliSplit_WAM.sendMessage, "function");
  assert.doesNotThrow(() => window.IntelliSplit_WAM.sendMessage("TICK"));
  assert.equal(wamElement.hidden, true);
  assert.equal(inputSelect.disabled, true);
  assert.equal(outputSelect.disabled, true);
  assert.equal(startButton.textContent, "Start web audio!");
  assert.equal(startButton.disabled, false);
}

main().catch((error) => {
  console.error(error);
  process.exitCode = 1;
});
