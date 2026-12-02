# Panoramica del progetto

## Scopo
IntelliSplit è un processore MIDI basato su iPlug2 che assegna dinamicamente le note MIDI in ingresso a una mano virtuale sinistra o destra e le instrada verso canali MIDI e transposizioni configurabili.

Il repository implementa una divisione dinamica anziché una divisione fissa. Mantiene un array da 128 elementi dell'attività della tastiera e ricava i candidati della divisione sinistra/destra dall'attività recente delle note. La qualità musicale dell'algoritmo non può essere confermata senza test dal vivo.

La GUI consente di selezionare a runtime l'algoritmo `Dynamic` o `Smooth Dynamic` e di salvare/importare tutti i parametri in file `.isplitpreset`.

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
- `IntelliSplit.h`: stato del plug-in e ID dei parametri.
- `SplitAlgorithm.h/.cpp`: interfaccia e implementazione originale `DynamicSplitAlgorithm`, indipendente da iPlug2.
- `SmoothedDynamicSplitAlgorithm.h/.cpp`: implementazione separata della variante Smooth basata sull'algoritmo originale.
- `tests/SplitAlgorithmTests.cpp`: test standalone dell'algoritmo.
- `IBarGraphControl.h`: controllo personalizzato per visualizzare attività e divisione.
- `ThreadSafeVector.h`: archivio protetto da mutex delle note instradate alle mani.
- `Utils.h`: funzioni di smoothing e tempo.
- `config.h`: metadati iPlug2 del plug-in e costanti di rendering/UI.
- `projects/`: progetti Visual Studio e Xcode.
- `config/`: proprietà di build Windows e macOS.
- `scripts/`: script Windows per bundle e post-build.
- `.github/workflows/`: automazione delle build Windows e macOS.
- `resources/`: icone, font, xib/storyboard e metadati della piattaforma.
- `docs/`: documentazione tecnica e documenti di analisi.

## Componenti principali
- `IntelliSplit`: proprietario iPlug2 di UI, parametri e routing MIDI; inoltra le note all'algoritmo.
- `ISplitAlgorithm`: API sostituibile; `DynamicSplitAlgorithm` è la strategia predefinita, `SmoothedDynamicSplitAlgorithm` è selezionabile a runtime e limita i movimenti bruschi del centro.
- `ThreadSafeVector<uint8_t>`: tiene traccia delle note assegnate a sinistra/destra per il routing.
- `IBarGraphControl<N_KEY>`: mostra l'attività della tastiera e il marcatore della divisione.
- `Utils`: calcola un decadimento di tipo esponenziale.

## Stato del repository
La build Windows VST3 Debug x64 e i test standalone dell'algoritmo sono stati eseguiti con esito positivo. La build macOS e il caricamento/routing MIDI in un host reale non sono stati verificati.
