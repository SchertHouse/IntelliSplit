# Compilazione e test

## Prerequisiti
- Checkout iPlug2 in `../../iPlug2` rispetto al repository, oppure `IPLUG2_ROOT` configurato correttamente.
- Dipendenze e SDK iPlug2.
- Windows: Visual Studio con MSVC v143 e Windows SDK 10.
- macOS: Xcode e runner macOS 15 per i workflow del repository.
- Python 3.12 per la configurazione dei workflow GitHub.

Il progetto dichiara C++17 in modo esplicito per MSVC e nei file `.xcconfig` macOS/iOS, necessario per le API standard utilizzate (`std::optional` e `std::clamp`). Le opzioni specifiche per architettura restano confinate alla configurazione di build; il codice applicativo è condiviso fra i target.

## Revisione iPlug2
Tutti e tre i workflow eseguono il checkout della revisione iPlug2 fissata `bae0ef8dae862d181e19abfbe38fcab24e36db8e` (2026-11-29); non serve un passaggio separato per riverificare l'hash del checkout. Il workflow AU applica allo specifico checkout uno script circoscritto che corregge i warning Clang relativi a VLA, prototipi C e conversioni di dimensione.

## Pacchetti pubblicati dalle Actions
I workflow di packaging sono avviati manualmente. Ciascuno crea in `docs/release` un ZIP che contiene unicamente il bundle del plug-in per quella piattaforma, verifica che non ci siano file esterni al bundle, lo carica come artifact della run e aggiorna l'asset omonimo nella GitHub Release con tag `latest`:

- Windows VST3: `IntelliSplit_win_vst3.zip`
- macOS VST3 Universal: `IntelliSplit_mac_vst3.zip`
- macOS AU Universal: `IntelliSplit_mac_au.zip`

Il tag `latest` mantiene stabili i link usati dalla pagina in `docs/index.html`; gli asset preesistenti vengono sovrascritti quando si riesegue il workflow corrispondente. I workflow richiedono il permesso `contents: write` per aggiornare la release.

## Windows
La soluzione è `IntelliSplit.sln`. Il progetto VST3 è `projects/IntelliSplit-vst3.vcxproj`.

Prima di compilare è necessario preparare la dipendenza ONNX Runtime fissata e verificata:

```powershell
python scripts\prepare_onnxruntime.py --platform windows --output build-win\deps\onnxruntime
```

Supporta configurazioni Debug, Release e Tracer per Win32 e x64. L'estensione del target è `.vst3`.

Comando MSBuild rappresentativo del workflow:

```powershell
msbuild "<IntelliSplit-vst3.vcxproj>" /m /t:Build /p:SolutionDir="<repository>/" /p:Configuration=Release /p:Platform=x64 /p:WindowsTargetPlatformVersion=10.0 /verbosity:minimal
```

Il progetto Visual Studio scrive gli artefatti x64 in `build-win\vst3\x64\<Configuration>\`.

La proprietà post-build richiama `scripts\postbuild-win.bat` e può creare un bundle VST3 e copiarlo nei percorsi standard dei plug-in VST3.

Non viene dichiarato alcun percorso esatto locale per il plug-in Cantabile 4. L'utente deve determinare e verificare il percorso di scansione dell'host.

## Debug
Compilare Debug|x64 e collegare Visual Studio a Cantabile 4 oppure avviare Cantabile 4 sotto il debugger, se supportato. Impostare il percorso del plug-in VST3 sul bundle compilato localmente.

L'output PDB è configurato in `config\IntelliSplit-win.props` come `build-win\pdbs\IntelliSplit_x64.pdb`.

## Procedura di test Windows (futura)
1. Compilare Debug|x64.
2. Installare o esporre il bundle VST3 a Cantabile 4.
3. Caricare IntelliSplit e verificare che riceva note MIDI e invii i messaggi in uscita.
4. Inoltrare una tastiera o sorgente MIDI al plug-in.
5. Selezionare due canali MIDI distinti sulla stessa uscita MIDI per le mani sinistra e destra.
6. Testare i canali, gli spostamenti di ottava -1, 0 e +1, tutte le modalità di priorità, reset e automazione dei parametri globali.
7. Tenere e rilasciare note duplicate e testare il retrigger.
8. Cambiare canali/trasposizione mentre le note sono tenute.
9. Verificare il comportamento di All Notes Off.
10. Salvare e ripristinare rack/preset di Cantabile e stato del plug-in.
11. Provare gli spostamenti di ottava negativi, zero e positivi, verificando che le note trasposte oltre 0-127 non vengano inviate; provare Min/Max ai limiti 0 e 127.
12. Tenere MIDI in riproduzione, aprire/chiudere ripetutamente la UI e verificare aggiornamento del grafico e assenza di glitch audio.

Tale test non è stato eseguito in questa fase di analisi.

## macOS
Il workflow macOS:
- controlla iPlug2;
- scarica SDK e dipendenze precompilate iPlug2;
- compila `projects/IntelliSplit-macOS.xcodeproj` con `-target VST3` o `-target AU`;
- richiede `arm64 x86_64`;
- disabilita il code signing;
- pacchettizza i bundle e aggiorna l'asset macOS corrispondente della release `latest`.

La build universale richiede il staging ONNX Runtime (eseguito automaticamente nei workflow):

```bash
python scripts/prepare_onnxruntime.py --platform macos --output build-mac/deps/onnxruntime
```

Il workflow `IntelliSplit-macOS-AU.yml` attende il bundle AU in `$HOME/Library/Audio/Plug-Ins/Components/IntelliSplit.component`, quindi lo pacchettizza come `IntelliSplit_mac_au.zip`.

La build AU Release universale è riuscita in [GitHub Actions](https://github.com/SchertHouse/IntelliSplit/actions/runs/46564470216) con Xcode 16.4, macOS SDK 15.5 e `ARCHS="arm64 x86_64"`. La build verifica compilazione e packaging, non il caricamento o il funzionamento in un host. Nessuna build macOS è stata eseguita localmente.
Sul Mac verificare inoltre l'apertura/chiusura ripetuta della UI, aggiornamenti del grafico durante MIDI, automazione di Init.Split, scale Retina e comportamento sia AU sia VST3.

## Comandi di build macOS
VST3:

```bash
xcodebuild -project projects/IntelliSplit-macOS.xcodeproj -target VST3 -configuration Release -sdk macosx ARCHS="arm64 x86_64" ONLY_ACTIVE_ARCH=NO build
```

AU:

```bash
xcodebuild -project projects/IntelliSplit-macOS.xcodeproj -target AU -configuration Release -sdk macosx ARCHS="arm64 x86_64" ONLY_ACTIVE_ARCH=NO build
```

## Test algoritmo
I test indipendenti da iPlug2 sono in `tests\SplitAlgorithmTests.cpp`. Da **Developer Command Prompt for VS 2022**, nella radice del repository:

```bat
cl /nologo /EHsc /std:c++17 /I . /c tests\SplitAlgorithmTests.cpp /Fo"%TEMP%\SplitAlgorithmTests.obj"
cl /nologo /EHsc /std:c++17 /I . /c SplitAlgorithm.cpp /Fo"%TEMP%\SplitAlgorithm.obj"
cl /nologo /EHsc /std:c++17 /I . /c SmoothedDynamicSplitAlgorithm.cpp /Fo"%TEMP%\SmoothedDynamicSplitAlgorithm.obj"
link /nologo "%TEMP%\SplitAlgorithmTests.obj" "%TEMP%\SplitAlgorithm.obj" "%TEMP%\SmoothedDynamicSplitAlgorithm.obj" /OUT:"%TEMP%\SplitAlgorithmTests.exe"
"%TEMP%\SplitAlgorithmTests.exe"
```

I test coprono entrambe le strategie, assegnazione sinistra/destra/entrambe, limite di spostamento del centro Smooth Dynamic, limiti Min/Max, ciclo di rilascio/decadimento e Smooth pari a zero. Il test manuale del routing MIDI e dell'import/export preset nell'host rimane necessario.

Il routing delle note MIDI, inclusi il canale e la nota trasposti per il Note Off e il rilascio selettivo di una mano, si testa indipendentemente:

```bat
cl /nologo /EHsc /std:c++17 /I . tests\MidiRoutingLedgerTests.cpp /Fe:"%TEMP%\MidiRoutingLedgerTests.exe"
"%TEMP%\MidiRoutingLedgerTests.exe"
```

## Test acquisizione MIDI supervisionata
I test standalone per la coda e lo stato delle sessioni sono in `tests\MidiTrainingCaptureTests.cpp`. Dalla radice del repository, in un Developer Command Prompt:

```bat
cl /nologo /EHsc /std:c++17 /I . /c tests\MidiTrainingCaptureTests.cpp /Fo"%TEMP%\MidiTrainingCaptureTests.obj"
cl /nologo /EHsc /std:c++17 /I . /c MidiTrainingCapture.cpp /Fo"%TEMP%\MidiTrainingCapture.obj"
link /nologo "%TEMP%\MidiTrainingCaptureTests.obj" "%TEMP%\MidiTrainingCapture.obj" /OUT:"%TEMP%\MidiTrainingCaptureTests.exe"
"%TEMP%\MidiTrainingCaptureTests.exe"
```

I test verificano FIFO, overflow, inizio/pausa/ripresa/stop e tagging di mano/sessione. La suite dedicata al worker verifica separatamente consumo asincrono e formato CSV; l'esperienza di acquisizione resta da verificare in un host.

Il worker e il formato CSV si verificano con:

```bat
cl /nologo /EHsc /std:c++17 /I . /c tests\MidiTrainingDatasetWorkerTests.cpp /Fo"%TEMP%\MidiTrainingDatasetWorkerTests.obj"
cl /nologo /EHsc /std:c++17 /I . /c MidiTrainingCapture.cpp /Fo"%TEMP%\MidiTrainingCapture.obj"
cl /nologo /EHsc /std:c++17 /I . /c MidiFeatureExtractor.cpp /Fo"%TEMP%\MidiFeatureExtractor.obj"
cl /nologo /EHsc /std:c++17 /I . /c MidiTrainingDatasetWorker.cpp /Fo"%TEMP%\MidiTrainingDatasetWorker.obj"
link /nologo "%TEMP%\MidiTrainingDatasetWorkerTests.obj" "%TEMP%\MidiTrainingCapture.obj" "%TEMP%\MidiFeatureExtractor.obj" "%TEMP%\MidiTrainingDatasetWorker.obj" /OUT:"%TEMP%\MidiTrainingDatasetWorkerTests.exe"
"%TEMP%\MidiTrainingDatasetWorkerTests.exe"
```

Il worker conserva i template RIGHT/LEFT e la sequenza FULL. Il test copre l'acquisizione FULL, il modello sequenziale, il round-trip binario e il round-trip CSV. Per addestrare dalla UI, registra RIGHT, LEFT e FULL, quindi premi TRAIN; in alternativa usa EXPORT per salvare il CSV, LOAD CSV per ricaricarlo e TRAIN per costruire il modello. Il modello allinea il FULL alle due mani usando pitch, timing relativo, durata e velocità.

Il worker Neural verifica il fallback senza modello, il caricamento del modello sequenziale e il matching asincrono:

```bat
cl /nologo /EHsc /std:c++17 /I . /I build-win\deps\onnxruntime\include /c tests\NeuralInferenceWorkerTests.cpp /Fo"%TEMP%\NeuralInferenceWorkerTests.obj"
cl /nologo /EHsc /std:c++17 /I . /I build-win\deps\onnxruntime\include /c MidiTrainingCapture.cpp /Fo"%TEMP%\MidiTrainingCapture.obj"
cl /nologo /EHsc /std:c++17 /I . /c MidiFeatureExtractor.cpp /Fo"%TEMP%\MidiFeatureExtractor.obj"
cl /nologo /EHsc /std:c++17 /I . /c NeuralInferenceWorker.cpp /Fo"%TEMP%\NeuralInferenceWorker.obj"
link /nologo "%TEMP%\NeuralInferenceWorkerTests.obj" "%TEMP%\MidiTrainingCapture.obj" "%TEMP%\MidiFeatureExtractor.obj" "%TEMP%\NeuralInferenceWorker.obj" /OUT:"%TEMP%\NeuralInferenceWorkerTests.exe"
"%TEMP%\NeuralInferenceWorkerTests.exe"
```

Il routing Neural ritarda Note On/Off in base al controllo 0-100 ms. Se il matcher non trova un allineamento o il worker non risponde entro la scadenza, viene usato l'algoritmo tradizionale selezionato come fallback. I preset includono i parametri e i byte del modello sequenziale.

## Contratto feature e trainer ONNX
Test C++ standalone del contratto feature:

```bat
cl /nologo /EHsc /std:c++17 /I . /c tests\MidiFeatureExtractorTests.cpp /Fo"%TEMP%\MidiFeatureExtractorTests.obj"
cl /nologo /EHsc /std:c++17 /I . /c MidiTrainingCapture.cpp /Fo"%TEMP%\MidiTrainingCapture.obj"
cl /nologo /EHsc /std:c++17 /I . /c MidiFeatureExtractor.cpp /Fo"%TEMP%\MidiFeatureExtractor.obj"
link /nologo "%TEMP%\MidiFeatureExtractorTests.obj" "%TEMP%\MidiTrainingCapture.obj" "%TEMP%\MidiFeatureExtractor.obj" /OUT:"%TEMP%\MidiFeatureExtractorTests.exe"
"%TEMP%\MidiFeatureExtractorTests.exe"
```

Le utility ML usano Python 3.12 e le dipendenze fissate in `ml\requirements.txt` (`python -m pip install -r ml\requirements.txt`). I test si eseguono con `python -m unittest tests.test_feature_contract tests.test_train_model`; `python -m ml.generate_synthetic_data C:\temp\synthetic.csv` crea solo dati giocattolo, non rappresentativi di pianisti. Con dati reali etichettati nel formato CSV dichiarato da `ml\train_model.py`, il trainer ricostruisce le feature sequenziali per CSV v1, applica augmentation di trasposizione, separa temporalmente gli esempi di ogni sessione, esporta ONNX con metadati v2 e confronta le predizioni PyTorch/ONNX Runtime. I modelli v1 precedenti non sono caricati dal plug-in. Le metriche sintetiche non devono essere presentate come accuratezza reale.

## Verifiche recenti
La build Windows Release x64 della soluzione e i test standalone C++ del capture, dataset worker e matcher sequenziale sono riusciti. Il test reale dei MIDI Bach ha raggiunto il 100% delle 555 note del brano completo. Una prova in host resta da completare.
