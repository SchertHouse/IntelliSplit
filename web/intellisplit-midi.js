(() => {
  const inputSelect = document.getElementById("midiInSelect");
  const outputSelect = document.getElementById("midiOutSelect");
  const startButton = document.getElementById("startWebAudioButton");
  const fullscreenButton = document.getElementById("fullScreenButton");
  const wamContainer = document.getElementById("wam");
  const welcomeMessage = document.getElementById("welcomeMessage");
  const welcomeMessageText = document.getElementById("welcomeMessageText");
  const canvas = document.getElementById("canvas");
  const statusElement = document.getElementById("status");
  window.onerror = function (message, source, line, column, error) {
    const details = error?.stack || `${message} (${source || "unknown"}:${line || 0}:${column || 0})`;
    console.error("IntelliSplit Web runtime error:", details);
    if (statusElement) statusElement.textContent = `JavaScript error: ${message}`;
    return true;
  };

  const translations = {
    it: {
      languageGroup: "Seleziona lingua",
      languageLabel: "Lingua",
      switchItalian: "Passa all'italiano",
      switchEnglish: "Passa all'inglese",
      welcomeMessage: "Premi «Avvia Web Audio» per iniziare. In questa versione puoi scegliere tra Dynamic e Smooth Dynamic; l’algoritmo Neural non è disponibile.",
      start: "Avvia Web Audio",
      stop: "Ferma Web Audio",
      fullscreen: "Schermo intero",
      mainPage: "Pagina principale",
      mainPageAria: "Torna alla pagina principale",
      midiInput: "Ingresso MIDI",
      midiOutput: "Uscita MIDI",
      selectMidiInput: "Seleziona ingresso MIDI",
      selectMidiOutput: "Seleziona uscita MIDI",
      noMidiInput: "Nessun ingresso MIDI disponibile",
      noMidiOutput: "Nessuna uscita MIDI disponibile",
      midiUnsupported: "Web MIDI non è supportato da questo browser"
    },
    en: {
      languageGroup: "Select language",
      languageLabel: "Language",
      switchItalian: "Switch to Italian",
      switchEnglish: "Switch to English",
      welcomeMessage: "Press “Start web audio!” to get started. This version offers Dynamic and Smooth Dynamic; the Neural algorithm is not available.",
      start: "Start web audio!",
      stop: "Stop web audio!",
      fullscreen: "Fullscreen",
      mainPage: "Main page",
      mainPageAria: "Return to the main page",
      midiInput: "MIDI input",
      midiOutput: "MIDI output",
      selectMidiInput: "Select MIDI input",
      selectMidiOutput: "Select MIDI output",
      noMidiInput: "No MIDI input devices",
      noMidiOutput: "No MIDI output devices",
      midiUnsupported: "Web MIDI is not supported by this browser"
    }
  };
  const preferredLanguage = navigator.languages?.[0] || navigator.language;
  let currentLanguage = /^it(?:[-_]|$)/i.test(preferredLanguage || "") ? "it" : "en";
  try {
    const savedLanguage = window.localStorage.getItem("intellisplit.language");
    if (savedLanguage === "it" || savedLanguage === "en") currentLanguage = savedLanguage;
  } catch (error) {
    console.warn("Unable to read the saved language preference.", error);
  }
  let midiAccessPromise;
  let midiAccess;
  let midiAccessError;
  let attachedMidiInput;
  let audioStarting = false;
  let audioStarted = false;
  let canvasBaseSize;
  let canvasDisplayScale = 1;
  let canvasResizeObserver;
  let canvasResizeInitialized = false;
  let canvasResizeFrame = null;
  let canvasInputScalingInitialized = false;
  let popupMenuPositionObserver;
  let lastCanvasPopupPointer;

  function showUnavailable(select, device, error) {
    const language = translations[currentLanguage];
    const label = language[device];
    const option = new Option(
      error
        ? `${label}: ${error.message || error.name}`
        : language[device === "midiInput" ? "noMidiInput" : "noMidiOutput"],
      ""
    );
    select.replaceChildren(option);
    select.disabled = true;
  }

  function populateSelect(select, ports, device, onSelect) {
    const language = translations[currentLanguage];
    const previousId = select.value;
    const options = Array.from(ports.values());
    select.replaceChildren(new Option(
      language[device === "midiInput" ? "selectMidiInput" : "selectMidiOutput"],
      ""
    ));

    for (const port of options) {
      select.appendChild(new Option(port.name || port.manufacturer || language[device], port.id));
    }

    if (options.length === 0) {
      showUnavailable(select, device);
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
    populateSelect(inputSelect, midiAccess.inputs, "midiInput", (port) => {
      if (wam && audioStarted && port && attachedMidiInput !== port) {
        wam.midiIn = port;
        attachedMidiInput = port;
      }
    });
    populateSelect(outputSelect, midiAccess.outputs, "midiOutput", (port) => {
      if (wam && audioStarted) wam.midiOut = port;
    });
  }

  function requestMidiAccess() {
    if (midiAccessPromise) return midiAccessPromise;

    if (!navigator.requestMIDIAccess) {
      midiAccessError = new Error(translations[currentLanguage].midiUnsupported);
      showUnavailable(inputSelect, "midiInput", midiAccessError);
      showUnavailable(outputSelect, "midiOutput", midiAccessError);
      return Promise.reject(midiAccessError);
    }

    try {
      midiAccessPromise = navigator.requestMIDIAccess().then(
        (access) => {
          midiAccess = access;
          midiAccessError = null;
          midiAccess.onstatechange = refreshMidiDevices;
          refreshMidiDevices();
          return access;
        },
        (error) => {
          midiAccessPromise = null;
          midiAccessError = error;
          showUnavailable(inputSelect, "midiInput", error);
          showUnavailable(outputSelect, "midiOutput", error);
          throw error;
        }
      );
    } catch (error) {
      midiAccessError = error;
      showUnavailable(inputSelect, "midiInput", error);
      showUnavailable(outputSelect, "midiOutput", error);
      return Promise.reject(error);
    }

    return midiAccessPromise;
  }

  function resizeCanvasToFit() {
    if (!canvas || !wamContainer || wamContainer.hidden) return;

    if (!canvasBaseSize) {
      canvasBaseSize = {
        width: Number.parseFloat(canvas.style.width),
        height: Number.parseFloat(canvas.style.height)
      };
      if (!canvasBaseSize.width || !canvasBaseSize.height) {
        canvasBaseSize = null;
        return;
      }
    }

    const availableWidth = wamContainer.clientWidth;
    const availableHeight = wamContainer.clientHeight;
    if (availableWidth <= 0 || availableHeight <= 0) return;

    canvasDisplayScale = Math.min(
      availableWidth / canvasBaseSize.width,
      availableHeight / canvasBaseSize.height
    );
    const displayWidth = canvasBaseSize.width * canvasDisplayScale;
    const displayHeight = canvasBaseSize.height * canvasDisplayScale;
    const currentWidth = Number.parseFloat(canvas.style.width);
    const currentHeight = Number.parseFloat(canvas.style.height);
    if (!Number.isFinite(currentWidth) || Math.abs(currentWidth - displayWidth) > 0.1)
      canvas.style.width = `${displayWidth}px`;
    if (!Number.isFinite(currentHeight) || Math.abs(currentHeight - displayHeight) > 0.1)
      canvas.style.height = `${displayHeight}px`;
  }

  function scheduleCanvasResize() {
    if (canvasResizeFrame !== null) return;
    canvasResizeFrame = window.requestAnimationFrame(() => {
      canvasResizeFrame = null;
      resizeCanvasToFit();
    });
  }

  function scaleGraphicsCallback(name, coordinateIndices) {
    const module = window.Module;
    const callback = module && module[name];
    if (typeof callback !== "function" || callback.isResponsiveCanvasCallback) return;

    const scaledCallback = function (...args) {
      for (const index of coordinateIndices) {
        if (typeof args[index] === "number") {
          args[index] /= canvasDisplayScale;
        }
      }
      return callback.apply(this, args);
    };
    scaledCallback.isResponsiveCanvasCallback = true;
    module[name] = scaledCallback;
  }

  function installCanvasInputScaling() {
    if (canvasInputScalingInitialized || !canvasBaseSize) return;
    canvasInputScalingInitialized = true;

    function getCanvasScales() {
      const rect = canvas.getBoundingClientRect();
      return {
        rect,
        x: rect.width / canvasBaseSize.width,
        y: rect.height / canvasBaseSize.height
      };
    }

    function toCanvasCoordinate(value, rectOrigin, scale) {
      return (rectOrigin | 0) + (value - rectOrigin) / scale;
    }

    function scaleMouseEvent(event) {
      if (event.target !== canvas) return;

      const {rect, x, y} = getCanvasScales();
      if (x <= 0 || y <= 0) return;
      if (event.type === "mouseup") {
        lastCanvasPopupPointer = {
          x: (event.clientX - rect.left) / x,
          y: (event.clientY - rect.top) / y,
          timestamp: Date.now()
        };
      }

      // Emscripten's normal DOM callbacks do not compensate for CSS-only canvas scaling.
      Object.defineProperty(event, "clientX", {
        configurable: true,
        value: toCanvasCoordinate(event.clientX, rect.left, x)
      });
      Object.defineProperty(event, "clientY", {
        configurable: true,
        value: toCanvasCoordinate(event.clientY, rect.top, y)
      });

      if (typeof event.movementX === "number") {
        Object.defineProperty(event, "movementX", {
          configurable: true,
          value: event.movementX / x
        });
      }
      if (typeof event.movementY === "number") {
        Object.defineProperty(event, "movementY", {
          configurable: true,
          value: event.movementY / y
        });
      }
    }

    function scaleTouchEvent(event) {
      if (event.target !== canvas) return;

      const {rect, x, y} = getCanvasScales();
      if (x <= 0 || y <= 0) return;
      if (event.type === "touchend" && event.changedTouches.length > 0) {
        const touch = event.changedTouches[0];
        lastCanvasPopupPointer = {
          x: (touch.clientX - rect.left) / x,
          y: (touch.clientY - rect.top) / y,
          timestamp: Date.now()
        };
      }

      const mappedTouches = new Map();
      const mapTouchList = (touchList) => Array.from(touchList, (touch) => {
        if (!mappedTouches.has(touch.identifier)) {
          mappedTouches.set(touch.identifier, {
            identifier: touch.identifier,
            screenX: touch.screenX,
            screenY: touch.screenY,
            clientX: toCanvasCoordinate(touch.clientX, rect.left, x),
            clientY: toCanvasCoordinate(touch.clientY, rect.top, y),
            pageX: touch.pageX,
            pageY: touch.pageY,
            isChanged: 0,
            onTarget: 0
          });
        }
        return mappedTouches.get(touch.identifier);
      });

      for (const property of ["touches", "changedTouches", "targetTouches"]) {
        Object.defineProperty(event, property, {
          configurable: true,
          value: mapTouchList(event[property])
        });
      }
    }

    for (const type of ["mousedown", "mouseup", "mousemove", "mouseenter", "mouseleave", "wheel"]) {
      document.addEventListener(type, scaleMouseEvent, true);
    }
    for (const type of ["touchstart", "touchend", "touchmove", "touchcancel"]) {
      document.addEventListener(type, scaleTouchEvent, true);
    }
  }

  function installPopupMenuPositioning() {
    if (
      popupMenuPositionObserver ||
      !window.MutationObserver ||
      !document.body ||
      !canvasBaseSize
    ) return;

    const adjustedPanels = new WeakSet();
    const adjustPanelPosition = (panel) => {
      if (panel.dataset.depth !== "0" || adjustedPanels.has(panel)) return;

      const rect = canvas.getBoundingClientRect();
      const scaleX = rect.width / canvasBaseSize.width;
      const scaleY = rect.height / canvasBaseSize.height;
      if (scaleX <= 0 || scaleY <= 0) return;

      const panelRect = panel.getBoundingClientRect();
      const left = rect.left + (Number.parseFloat(panel.style.left) - rect.left) * scaleX;
      let top = rect.top + (Number.parseFloat(panel.style.top) - rect.top) * scaleY;
      if (!Number.isFinite(left) || !Number.isFinite(top)) return;
      if (lastCanvasPopupPointer && Date.now() - lastCanvasPopupPointer.timestamp < 500) {
        top = Math.max(top, rect.top + (lastCanvasPopupPointer.y + 11) * scaleY);
      }
      panel.style.left = `${Math.round(Math.max(4, Math.min(
        left,
        window.innerWidth - panelRect.width - 4
      )))}px`;
      panel.style.top = `${Math.round(Math.max(4, Math.min(
        top,
        window.innerHeight - panelRect.height - 4
      )))}px`;
      adjustedPanels.add(panel);
    };

    const inspectAddedNode = (node) => {
      if (node.nodeType !== 1) return;

      if (node.matches(".iplug-popup-menu__panel[data-depth='0']")) {
        adjustPanelPosition(node);
      }
      node.querySelectorAll(".iplug-popup-menu__panel[data-depth='0']").forEach(
        adjustPanelPosition
      );
    };

    popupMenuPositionObserver = new window.MutationObserver((records) => {
      for (const record of records) {
        for (const node of record.addedNodes) {
          inspectAddedNode(node);
        }
      }
    });
    popupMenuPositionObserver.observe(document.body, {childList: true, subtree: true});
  }

  function installResponsiveCanvas() {
    if (!canvas || !wamContainer) return;

    resizeCanvasToFit();
    installPopupMenuPositioning();
    if (canvas.getRootNode().constructor.name === "ShadowRoot") {
      scaleGraphicsCallback("_iGraphicsMouseCallback", [2, 3, 4, 5]);
      scaleGraphicsCallback("_iGraphicsWheelCallback", [1, 2]);
      scaleGraphicsCallback("_iGraphicsTouchCallback", [3, 4, 5, 6]);
    } else {
      installCanvasInputScaling();
    }

    if (canvasResizeInitialized) return;
    canvasResizeInitialized = true;
    if (window.ResizeObserver) {
      canvasResizeObserver = new window.ResizeObserver(scheduleCanvasResize);
      canvasResizeObserver.observe(wamContainer);
    } else {
      window.addEventListener("resize", scheduleCanvasResize);
    }
    document.addEventListener("fullscreenchange", scheduleCanvasResize);
  }

  let fullscreenTransitionPending = false;
  window.toggleFullScreen = function () {
    if (fullscreenTransitionPending) return;

    const isFullscreen = Boolean(document.fullscreenElement);
    const receiver = isFullscreen ? document : document.documentElement;
    const method = isFullscreen ? document.exitFullscreen : receiver.requestFullscreen;
    if (typeof method !== "function") {
      console.error("The Fullscreen API is not available in this browser.");
      return;
    }

    fullscreenTransitionPending = true;
    try {
      return Promise.resolve(method.call(receiver))
        .catch((error) => {
          console.error("Unable to change fullscreen mode.", error);
        })
        .finally(() => {
          fullscreenTransitionPending = false;
        });
    } catch (error) {
      fullscreenTransitionPending = false;
      console.error("Unable to change fullscreen mode.", error);
    }
  };

  // The iPlug template reloads these classic scripts on every start.
  let wamScriptsLoaded = false;
  if (document.head) {
    const appendHeadChild = document.head.appendChild;
    document.head.appendChild = function (script) {
      if (!script || typeof script.src !== "string") {
        return appendHeadChild.call(this, script);
      }

      const src = script.src;
      const isWamScript =
        src.endsWith("/scripts/wam-controller.js") ||
        src.endsWith("/scripts/IntelliSplit-awn.js");

      if (wamScriptsLoaded && isWamScript) {
        Promise.resolve().then(() => script.onload?.());
        return script;
      }

      if (src.endsWith("/scripts/IntelliSplit-awn.js")) {
        const onload = script.onload;
        script.onload = function (...args) {
          wamScriptsLoaded = true;
          return onload.apply(this, args);
        };
      }

      return appendHeadChild.call(this, script);
    };
  }

  const originalStartWebAudio = window.startWebAudio;
  const originalConnectionsDone = window.connectionsDone;

  window.connectionsDone = function (...args) {
    audioStarting = false;
    audioStarted = true;
    const result = originalConnectionsDone.apply(this, args);
    installResponsiveCanvas();
    welcomeMessage.hidden = true;
    startButton.textContent = translations[currentLanguage].stop;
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

    wamContainer.hidden = true;
    welcomeMessage.hidden = false;
    inputSelect.disabled = true;
    outputSelect.disabled = true;
    startButton.textContent = translations[currentLanguage].start;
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
  const mainPageIcon = document.createElementNS("http://www.w3.org/2000/svg", "svg");
  mainPageIcon.setAttribute("class", "exit-icon");
  mainPageIcon.setAttribute("viewBox", "0 0 24 24");
  mainPageIcon.setAttribute("aria-hidden", "true");
  mainPageIcon.setAttribute("focusable", "false");
  const mainPageIconPath = document.createElementNS("http://www.w3.org/2000/svg", "path");
  mainPageIconPath.setAttribute("d", "M13 4H4v16h9M10 12h10m-4-4 4 4-4 4");
  mainPageIconPath.setAttribute("fill", "none");
  mainPageIconPath.setAttribute("stroke", "currentColor");
  mainPageIconPath.setAttribute("stroke-linecap", "round");
  mainPageIconPath.setAttribute("stroke-linejoin", "round");
  mainPageIconPath.setAttribute("stroke-width", "2");
  mainPageIcon.appendChild(mainPageIconPath);
  const mainPageLabel = document.createElement("span");
  mainPageLink.appendChild(mainPageIcon);
  mainPageLink.appendChild(mainPageLabel);
  const languageSwitcher = document.createElement("div");
  languageSwitcher.className = "language-switcher";
  languageSwitcher.setAttribute("role", "group");
  const languageLabel = document.createElement("span");
  languageLabel.className = "language-switcher-label";
  languageSwitcher.appendChild(languageLabel);

  const languageButtons = ["it", "en"].map((language) => {
    const button = document.createElement("button");
    button.type = "button";
    button.className = "language-button";
    button.textContent = language.toUpperCase();
    button.setAttribute("data-language", language);
    button.addEventListener("click", () => {
      setLanguage(language);
      try {
        window.localStorage.setItem("intellisplit.language", language);
      } catch (error) {
        console.warn("Unable to save the language preference.", error);
      }
    });
    languageSwitcher.appendChild(button);
    return button;
  });

  const footerControls = document.createElement("footer");
  footerControls.id = "footerControls";
  footerControls.appendChild(mainPageLink);
  footerControls.appendChild(fullscreenButton);
  footerControls.appendChild(languageSwitcher);
  document.body.appendChild(footerControls);

  function setLanguage(language) {
    currentLanguage = language;
    const labels = translations[language];
    document.documentElement.lang = language;
    welcomeMessageText.textContent = labels.welcomeMessage;
    startButton.textContent = audioStarted ? labels.stop : labels.start;
    fullscreenButton.textContent = labels.fullscreen;
    mainPageLabel.textContent = labels.mainPage;
    mainPageLink.setAttribute("aria-label", labels.mainPageAria);
    languageSwitcher.setAttribute("aria-label", labels.languageGroup);
    languageLabel.textContent = labels.languageLabel;
    languageButtons.forEach((button) => {
      button.setAttribute(
        "aria-label",
        button.dataset.language === "it" ? labels.switchItalian : labels.switchEnglish
      );
      button.setAttribute("aria-pressed", String(button.dataset.language === language));
    });

    if (midiAccess) {
      refreshMidiDevices();
      if (!audioStarted) {
        inputSelect.disabled = true;
        outputSelect.disabled = true;
      }
    } else if (midiAccessError) {
      showUnavailable(inputSelect, "midiInput", midiAccessError);
      showUnavailable(outputSelect, "midiOutput", midiAccessError);
    } else {
      inputSelect.replaceChildren(new Option(labels.selectMidiInput, ""));
      outputSelect.replaceChildren(new Option(labels.selectMidiOutput, ""));
    }
  }

  setLanguage(currentLanguage);
})();
