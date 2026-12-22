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
  const fullscreenButton = {textContent: "Fullscreen"};
  const statusElement = {textContent: ""};
  const runtimeErrors = [];
  const testConsole = {
    warn: (...args) => console.warn(...args),
    error: (...args) => runtimeErrors.push(args)
  };
  const wamElement = {hidden: true, clientWidth: 900, clientHeight: 600};
  const welcomeMessage = {hidden: false};
  const welcomeMessageText = {textContent: ""};
  const canvas = {
    style: {width: "452px", height: "480px"},
    getRootNode: () => ({constructor: {name: "HTMLDocument"}}),
    getBoundingClientRect() {
      return {
        left: 100,
        top: 50,
        width: Number.parseFloat(this.style.width),
        height: Number.parseFloat(this.style.height)
      };
    }
  };
  const progressElement = {};
  let resizeCallback;
  let animationFrameCallback;
  const buttons = {
    children: [progressElement],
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
  const appendedHeadChildren = [];
  let fullscreenRequestCount = 0;
  let resolveFullscreenRequest;
  const body = {
    children: [],
    appendChild(child) {
      this.children.push(child);
      return child;
    }
  };
  let popupMutationCallback;
  const window = {
    IntelliSplit_WAM: null,
    startWebAudio() {},
    localStorage: {
      value: null,
      getItem() {
        return this.value;
      },
      setItem(key, value) {
        this.value = value;
      }
    },
    ResizeObserver: class {
      constructor(callback) {
        resizeCallback = callback;
      }

      observe() {}
    },
    requestAnimationFrame(callback) {
      animationFrameCallback = callback;
      return 1;
    },
    MutationObserver: class {
      constructor(callback) {
        popupMutationCallback = callback;
      }

      observe() {}
    },
    innerWidth: 1280,
    innerHeight: 900,
    connectionsDone() {
      wamElement.hidden = false;
      startButton.disabled = true;
      this.initMidiComboBox();
    }
  };
  const document = {
    body,
    fullscreenElement: null,
    exitFullscreen() {
      this.fullscreenElement = null;
      return Promise.resolve();
    },
    head: {
      appendChild(child) {
        appendedHeadChildren.push(child);
        return child;
      }
    },
    listeners: {},
    addEventListener(type, callback) {
      this.listeners[type] = callback;
    },
    getElementById(id) {
      return {
        midiInSelect: inputSelect,
        midiOutSelect: outputSelect,
        startWebAudioButton: startButton,
        fullScreenButton: fullscreenButton,
        wam: wamElement,
        welcomeMessage,
        welcomeMessageText,
        canvas,
        buttons,
        status: statusElement
      }[id] || (id === "progress" ? progressElement : null);
    },
    createElement: makeFakeElement,
    createElementNS(namespace, tagName) {
      const element = makeFakeElement();
      element.tagName = tagName;
      element.namespaceURI = namespace;
      return element;
    },
    documentElement: {
      lang: "en",
      requestFullscreen() {
        fullscreenRequestCount++;
        document.fullscreenElement = document.documentElement;
        return new Promise((resolve) => {
          resolveFullscreenRequest = resolve;
        });
      }
    }
  };
  const context = vm.createContext({
    document,
    navigator: {
      language: "en",
      requestMIDIAccess: () => Promise.resolve(access)
    },
    window,
    Option: FakeOption,
    console: testConsole,
    Promise,
    Error,
    Array
  });

  vm.runInContext(
    fs.readFileSync(path.join(__dirname, "../web/intellisplit-midi.js"), "utf8"),
    context
  );
  const simulatedError = new Error("fullscreen transition failed");
  assert.equal(
    window.onerror(simulatedError.message, "index.html", 10, 5, simulatedError),
    true
  );
  assert.equal(statusElement.textContent, "JavaScript error: fullscreen transition failed");
  assert.deepEqual(runtimeErrors, [["IntelliSplit Web runtime error:", simulatedError.stack]]);

  const popupElement = {tagName: "DIV"};
  assert.equal(document.head.appendChild(popupElement), popupElement);
  assert.deepEqual(appendedHeadChildren, [popupElement]);

  const footerControls = body.children[0];
  const homeLink = footerControls.children[0];
  const languageSwitcher = footerControls.children[2];
  assert.equal(footerControls.children[1], fullscreenButton);
  assert.equal(homeLink.id, "mainPageButton");
  assert.equal(homeLink.href, "../");
  assert.equal(homeLink.children[0].tagName, "svg");
  assert.equal(homeLink.children[0].getAttribute("aria-hidden"), "true");
  assert.equal(homeLink.children[0].children[0].tagName, "path");
  assert.equal(homeLink.children[1].textContent, "Main page");
  const italianButton = languageSwitcher.children[1];
  const englishButton = languageSwitcher.children[2];
  italianButton.listeners.click();
  assert.equal(document.documentElement.lang, "it");
  assert.equal(startButton.textContent, "Avvia Web Audio");
  assert.equal(welcomeMessageText.textContent, "Premi «Avvia Web Audio» per iniziare. In questa versione puoi scegliere tra Dynamic e Smooth Dynamic; l’algoritmo Neural non è disponibile.");
  assert.equal(homeLink.children[1].textContent, "Pagina principale");
  assert.equal(italianButton.getAttribute("aria-pressed"), "true");
  assert.equal(window.localStorage.value, "it");
  englishButton.listeners.click();
  assert.equal(document.documentElement.lang, "en");
  assert.equal(startButton.textContent, "Start web audio!");
  assert.equal(welcomeMessageText.textContent, "Press “Start web audio!” to get started. This version offers Dynamic and Smooth Dynamic; the Neural algorithm is not available.");

  const enterFullscreen = window.toggleFullScreen();
  assert.equal(window.toggleFullScreen(), undefined);
  assert.equal(fullscreenRequestCount, 1);
  resolveFullscreenRequest();
  await enterFullscreen;
  assert.equal(document.fullscreenElement, document.documentElement);
  await window.toggleFullScreen();
  assert.equal(document.fullscreenElement, null);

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
  assert.equal(welcomeMessage.hidden, true);
  assert.equal(inputSelect.disabled, false);
  assert.equal(typeof input.onmidimessage, "function");
  italianButton.listeners.click();
  assert.equal(startButton.textContent, "Ferma Web Audio");
  assert.equal(fullscreenButton.textContent, "Schermo intero");
  assert.equal(inputSelect.options[0].text, "Seleziona ingresso MIDI");
  englishButton.listeners.click();
  assert.equal(startButton.textContent, "Stop web audio!");
  assert.equal(fullscreenButton.textContent, "Fullscreen");
  assert.equal(inputSelect.options[0].text, "Select MIDI input");
  assert.equal(canvas.style.width, "565px");
  assert.equal(canvas.style.height, "600px");

  const mouseEvent = {
    target: canvas,
    clientX: 100 + 565 / 2,
    clientY: 50 + 600 / 2,
    movementX: 5,
    movementY: 10
  };
  document.listeners.mousedown(mouseEvent);
  assert.equal(mouseEvent.clientX, 100 + 452 / 2);
  assert.equal(mouseEvent.clientY, 50 + 480 / 2);
  assert.equal(mouseEvent.movementX, 4);
  assert.equal(mouseEvent.movementY, 8);

  const touch = {
    identifier: 1,
    clientX: 100 + 565 / 2,
    clientY: 50 + 600 / 2,
    screenX: 400,
    screenY: 300,
    pageX: 400,
    pageY: 300
  };
  const touchEvent = {
    target: canvas,
    touches: [touch],
    changedTouches: [touch],
    targetTouches: [touch]
  };
  document.listeners.touchstart(touchEvent);
  assert.equal(touchEvent.touches[0].clientX, 100 + 452 / 2);
  assert.equal(touchEvent.touches[0].clientY, 50 + 480 / 2);
  assert.equal(touchEvent.changedTouches[0], touchEvent.touches[0]);

  document.listeners.mouseup({
    type: "mouseup",
    target: canvas,
    clientX: 100 + 92 * 1.25,
    clientY: 50 + 250 * 1.25,
    movementX: 0,
    movementY: 0
  });

  const popupPanel = {
    nodeType: 1,
    dataset: {depth: "0"},
    style: {left: "200px", top: "250px"},
    getBoundingClientRect: () => ({width: 100, height: 80}),
    matches: (selector) => selector === ".iplug-popup-menu__panel[data-depth='0']",
    querySelectorAll: () => []
  };
  popupMutationCallback([{addedNodes: [popupPanel]}]);
  assert.equal(popupPanel.style.left, "225px");
  assert.equal(popupPanel.style.top, "376px");

  wamElement.clientWidth = 400;
  wamElement.clientHeight = 500;
  resizeCallback();
  resizeCallback();
  assert.equal(canvas.style.width, "565px");
  assert.equal(typeof animationFrameCallback, "function");
  animationFrameCallback();
  animationFrameCallback = null;
  assert.equal(canvas.style.width, "400px");
  assert.ok(Math.abs(Number.parseFloat(canvas.style.height) - 400 * 480 / 452) < 0.001);
  const resizedMouseEvent = {
    target: canvas,
    clientX: 100 + 200,
    clientY: 50 + Number.parseFloat(canvas.style.height) / 2
  };
  document.listeners.mousemove(resizedMouseEvent);
  assert.equal(resizedMouseEvent.clientX, 100 + 452 / 2);

  await window.startWebAudio();
  await new Promise((resolve) => setImmediate(resolve));
  assert.equal(audioContextCloseCount, 1);
  assert.equal(disconnectCount, 1);
  assert.equal(workletPortCloseCount, 1);
  assert.equal(input.closeCount, 1);
  assert.equal(typeof window.IntelliSplit_WAM.sendMessage, "function");
  assert.doesNotThrow(() => window.IntelliSplit_WAM.sendMessage("TICK"));
  assert.equal(wamElement.hidden, true);
  assert.equal(welcomeMessage.hidden, false);
  assert.equal(inputSelect.disabled, true);
  assert.equal(outputSelect.disabled, true);
  assert.equal(startButton.textContent, "Start web audio!");
  assert.equal(startButton.disabled, false);
}

main().catch((error) => {
  console.error(error);
  process.exitCode = 1;
});
