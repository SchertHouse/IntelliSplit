# Panoramica del progetto

## Scopo
IntelliSplit è un processore MIDI basato su iPlug2 che assegna dinamicamente le note MIDI in ingresso a una mano virtuale sinistra o destra e le instrada verso canali MIDI e transposizioni configurabili.

Il repository implementa una divisione dinamica anziché una divisione fissa. Mantiene un array da 128 elementi dell'attività della tastiera e ricava i candidati della divisione sinistra/destra dall'attività recente delle note. La qualità musicale dell'algoritmo non può essere confermata senza test dal vivo.

La GUI consente di selezionare `Dynamic`, `Smooth Dynamic` o `Neural`, configurare la latenza Neural e gestire acquisizione RIGHT/LEFT/FULL, export CSV e caricamento del modello sequenziale. I preset `.isplitpreset` includono parametri e modello.

## Tecnologie
- C++ con iPlug2.
- iGraphics di iPlug2 per la GUI desktop.
- Target VST3 per Windows e macOS.
- Target AU per macOS.
- Visual Studio/MSBuild su Windows.
- Xcode/xcodebuild su macOS.
- Workflow GitHub Actions per le build Windows e macOS.

## iPlug2
Il repository non include iPlug2. La configurazione di build prevede una copia adiacente di `iPlug2` tramite `$(IPLUG2_ROOT)`/`../../iPlug2`.

I workflow di build Windows e macOS fissano la revisione iPlug2 `bae0ef8dae862d181e19abfbe38fcab24e36db8e` (2026-11-29). Questa è la revisione del framework usata nelle build descritte dal repository; il sorgente iPlug2 installato è esterno al repository.

## Formati
I target presenti nel repository includono:
- VST3 per Windows.
- VST3 per macOS.
- Target progetto AUv2/AU v2 e AUv3 per macOS.
- Target iOS AUv3 e standalone, sebbene i formati principali richiesti siano AU macOS e VST3 macOS/Windows.

AUv3 non è lo stesso target di AUv2; lo stato di ogni build deve essere verificato separatamente.

## Struttura delle cartelle
- `IntelliSplit.cpp`: costruttore del plug-in, disposizione UI, callback DSP e routing MIDI.
- `IntelliSplitState.cpp`: serializzazione dello stato host e lettura/scrittura dei preset.
- `IntelliSplit.h`: stato del plug-in e ID dei parametri.
- `SplitAlgorithm.h/.cpp`: interfaccia e implementazione originale `DynamicSplitAlgorithm`, indipendente da iPlug2.
- `SmoothedDynamicSplitAlgorithm.h/.cpp`: implementazione separata della variante Smooth basata sull'algoritmo originale.
- `tests/SplitAlgorithmTests.cpp`: test standalone dell'algoritmo.
- `MidiTrainingCapture.h/.cpp`: coda SPSC preallocata e gestione delle sessioni per acquisire eventi MIDI etichettati.
- `tests/MidiTrainingCaptureTests.cpp`: test standalone della coda e dello stato di acquisizione.
- `MidiTrainingDatasetWorker.h/.cpp`: consumo asincrono, template RIGHT/LEFT, sequenza FULL e serializzazione del modello.
- `tests/MidiTrainingDatasetWorkerTests.cpp`: test del consumo, allineamento e round-trip del modello sequenziale.
- `NeuralSequenceModel.h`: formato binario del brano FULL etichettato.
- `NeuralSequenceMatcher.h` e `NeuralInferenceWorker.h/.cpp`: matching locale fuori dal callback audio.
- `NeuralSplitCursor.h`: cursore Neural interpolato e assegnazione basata sul lato del cursore, con frizione configurabile.
- `tests/NeuralInferenceWorkerTests.cpp`: verifica del matching sequenziale asincrono.
- `tests/NeuralSplitCursorTests.cpp`: verifica dell'interpolazione, dell'assegnazione LEFT/RIGHT e della resistenza.
- `IBarGraphControl.h`: controllo personalizzato per visualizzare attività e divisione.
- `MidiRoutingLedger.h`: archivio FIFO preallocato delle destinazioni MIDI, senza lock nel percorso DSP.
- `Utils.h`: funzioni di smoothing.
- `config.h`: metadati iPlug2 del plug-in e costanti di rendering/UI.
- `projects/`: progetti Visual Studio e Xcode.
- `config/`: proprietà di build Windows e macOS.
- `scripts/`: script Windows per bundle e post-build.
- `.github/workflows/`: automazione delle build Windows e macOS.
- `resources/`: icone, font, xib/storyboard e metadati della piattaforma.
- `docs/`: documentazione tecnica e documenti di analisi.

## Componenti principali
- `IntelliSplit`: proprietario iPlug2 di UI, parametri e routing MIDI; inoltra le note all'algoritmo.
- `MidiTrainingCapture`: riceve Note On/Off e CC64 da `ProcessMidiMsg`, con timestamp in campioni e label RIGHT/LEFT/FULL. La UI consente di avviare le tre sessioni, mettere in pausa/riprendere, fermare ed esportare il dataset.
- `MidiTrainingDatasetWorker`: drena la coda fuori dal callback audio e allinea il FULL alle sequenze RIGHT/LEFT.
- `NeuralInferenceWorker`: esegue matching asincrono e restituisce RIGHT/LEFT quando la finestra locale coincide con la sequenza FULL.
- `IntelliSplit`: in modalità Neural ritarda Note On/Off secondo la manopola e instrada gli eventi senza classificazione tramite il cursore interpolato, mai tramite Dynamic/Smooth Dynamic.
- `ISplitAlgorithm`: API sostituibile; `DynamicSplitAlgorithm` è la strategia predefinita, `SmoothedDynamicSplitAlgorithm` è selezionabile a runtime e limita i movimenti bruschi del centro.
- `MidiRoutingLedger`: tiene traccia delle note instradate a sinistra/destra e dei relativi canali/pitch per i Note Off.
- `IBarGraphControl<N_KEY>`: mostra l'attività della tastiera e il marcatore della divisione.
- `Utils`: calcola un decadimento di tipo esponenziale.

## Stato del repository
La build Windows Release x64 della soluzione e i test standalone C++ del capture, dataset worker e matcher sequenziale sono passati. Il test reale dei MIDI Bach ha raggiunto il 100% delle 555 note del brano completo. La build macOS e il routing MIDI in host restano da verificare.
