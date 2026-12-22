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

function makeFakeElement() {
  return {
    children: [],
    dataset: {},
    attributes: {},
    listeners: {},
    setAttribute(name, value) {
      this.attributes[name] = value;
      if (name.startsWith("data-")) {
        const key = name.slice(5).replace(/-([a-z])/g, (_, letter) => letter.toUpperCase());
        this.dataset[key] = value;
      }
    },
    getAttribute(name) {
      return this.attributes[name] ?? null;
    },
    addEventListener(name, callback) {
      this.listeners[name] = callback;
    },
    appendChild(child) {
      this.children.push(child);
      return child;
    }
  };
}

async function main() {
  const inputSelect = new FakeSelect();
  const outputSelect = new FakeSelect();
  const startButton = {textContent: "Start web audio!", disabled: false};
  const welcomeMessage = {hidden: false};
  const welcomeMessageText = {textContent: ""};
  const progress = {};
  const buttons = {
    children: [],
    insertBefore(element) {
      this.children.push(element);
      if (element.id === "mainPageButton")
        this.mainPageLink = element;
    }
  };
  const input = {
    id: "input-1",
    name: "Fake MIDI input",
    closeCount: 0,
    close() {
      this.closeCount++;
      if (this.closeCount === 1)
        queueMicrotask(() => access.onstatechange?.());
    }
  };
  const output = {id: "output-1", name: "Fake MIDI output"};
  const access = {
    inputs: new Map([[input.id, input]]),
    outputs: new Map([[output.id, output]]),
    onstatechange: null
  };
  const wam = {
    inputAssignments: 0,
    set midiIn(port) {
      this.inputAssignments++;
      if (this._midiIn) {
        this._midiIn.close();
        this._midiIn.onmidimessage = null;
      }
      this._midiIn = port;
      port.onmidimessage = () => {};
    },
    get midiIn() {
      return this._midiIn;
    }
  };
  const window = {
    startWebAudio() {},
    localStorage: {
      getItem: () => null,
      setItem() {}
    },
    connectionsDone() {
      this.initMidiComboBox();
    },
    IntelliSplit_WAM: null
  };
  const navigator = {
    requestMIDIAccess: () => Promise.resolve(access)
  };
  const context = vm.createContext({
    document: {
      body: {appendChild() {}},
      getElementById: (id) => ({
        midiInSelect: inputSelect,
        midiOutSelect: outputSelect,
        startWebAudioButton: startButton,
        fullScreenButton: {textContent: "Fullscreen"},
        welcomeMessage,
        welcomeMessageText,
        buttons,
        progress
      })[id],
      createElement: makeFakeElement,
      createElementNS(namespace, tagName) {
        const element = makeFakeElement();
        element.tagName = tagName;
        element.namespaceURI = namespace;
        return element;
      },
      documentElement: {lang: "en"}
    },
    navigator,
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
  window.startWebAudio();
  await new Promise((resolve) => setImmediate(resolve));

  window.IntelliSplit_WAM = wam;
  window.connectionsDone();
  assert.equal(welcomeMessage.hidden, true);
  assert.equal(inputSelect.value, input.id);
  assert.equal(outputSelect.value, output.id);
  assert.equal(wam.inputAssignments, 1);

  access.onstatechange();
  await new Promise((resolve) => setImmediate(resolve));
  assert.equal(wam.inputAssignments, 1);
  assert.equal(input.closeCount, 0);
}

main().catch((error) => {
  console.error(error);
  process.exitCode = 1;
});
