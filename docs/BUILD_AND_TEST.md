# Compilazione e test

## Prerequisiti
- Checkout iPlug2 in `../../iPlug2` rispetto al repository, oppure `IPLUG2_ROOT` configurato correttamente.
- Dipendenze e SDK iPlug2.
- Windows: Visual Studio 2022 o Visual Studio Build Tools 2022 con MSVC v143 e Windows SDK 10.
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

Supporta configurazioni Debug, Release e Tracer per Win32 e x64. L'estensione del target è `.vst3`.

Comando MSBuild rappresentativo del workflow:

```powershell
msbuild "<IntelliSplit-vst3.vcxproj>" /m /t:Build /p:SolutionDir="<repository>/" /p:Configuration=Release /p:Platform=x64 /p:WindowsTargetPlatformVersion=10.0 /verbosity:minimal
```

Il progetto Visual Studio scrive gli artefatti x64 in `build-win\vst3\x64\<Configuration>\`.

La proprietà post-build richiama `scripts\postbuild-win.bat` e può creare un bundle VST3 e copiarlo nei percorsi standard dei plug-in VST3.

Il profilo locale VS Code avvia Cantabile da `%LOCALAPPDATA%\Programs\Cantabile\Cantabile.exe`; per usare un'installazione in un percorso diverso, aggiornare `IntelliSplit\.vscode\launch.json`.

## Debug
Compilare Debug|x64 e collegare Visual Studio a Cantabile 4 oppure avviare Cantabile 4 sotto il debugger, se supportato. Impostare il percorso del plug-in VST3 sul bundle compilato localmente.

L'output PDB VST3 x64 Debug è `build-win\pdbs\IntelliSplit-vst3_x64.pdb`, configurato in `config\IntelliSplit-win.props`.

### Profilo VS Code

Aprire `IntelliSplit.code-workspace` e avviare il profilo **Cantabile 4 - IntelliSplit Debug x64** con F5. Il task pre-lancio compila il target VST3 in Debug|x64; il debugger avvia Cantabile con la sessione `..\..\debug.cantabileSong` e carica i simboli da `build-win\pdbs`.

Il task usa MSBuild in `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools`. Se MSBuild è installato altrove, aggiornare `IntelliSplit\.vscode\tasks.json`. Chiudere Cantabile prima di premere F5, così il debugger avvia il processo che carica il plug-in appena compilato.

Per conservare la sessione insieme ai test del repository, si può salvarne una copia in `tests\host\Cantabile\`. La sessione corrente contiene percorsi assoluti ai plug-in e va aggiornata dall'host se cambia la posizione del repository.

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

Il worker conserva i template RIGHT/LEFT e la sequenza FULL. Il test copre l'acquisizione FULL, il modello sequenziale, il round-trip binario e il round-trip CSV. Per addestrare dalla UI, registra RIGHT, LEFT e FULL, quindi premi TRAIN; in alternativa usa EXPORT per salvare il CSV, LOAD CSV per ricaricarlo e TRAIN per costruire il modello. Il modello allinea il FULL alle due mani usando pitch, timing relativo, durata e velocità, preservando l'ordine acquisito quando più note condividono lo stesso timestamp. I modelli creati in precedenza non recuperano l'ordine perso: per applicare la correzione a un brano già addestrato, acquisisci di nuovo RIGHT, LEFT e FULL e premi TRAIN.

Il worker Neural verifica il comportamento senza modello, il caricamento del modello sequenziale nativo e il matching asincrono. Ogni evento locale può avanzare solo alla prossima nota attesa del FULL; un mismatch mantiene il cursore. Il test di sequenza lunga con variazioni di tempo verifica anche che la potatura del beam non elimini il match locale corrente. Solo GLOBAL può riallineare la sequenza dopo tre eventi non allineati.

```bat
cl /nologo /EHsc /std:c++17 /I . /c tests\NeuralInferenceWorkerTests.cpp /Fo"%TEMP%\NeuralInferenceWorkerTests.obj"
cl /nologo /EHsc /std:c++17 /I . /c MidiTrainingCapture.cpp /Fo"%TEMP%\MidiTrainingCapture.obj"
cl /nologo /EHsc /std:c++17 /I . /c MidiFeatureExtractor.cpp /Fo"%TEMP%\MidiFeatureExtractor.obj"
cl /nologo /EHsc /std:c++17 /I . /c NeuralInferenceWorker.cpp /Fo"%TEMP%\NeuralInferenceWorker.obj"
link /nologo "%TEMP%\NeuralInferenceWorkerTests.obj" "%TEMP%\MidiTrainingCapture.obj" "%TEMP%\MidiFeatureExtractor.obj" "%TEMP%\NeuralInferenceWorker.obj" /OUT:"%TEMP%\NeuralInferenceWorkerTests.exe"
"%TEMP%\NeuralInferenceWorkerTests.exe"
```

Il log diagnostico di avanzamento è controllato da `INTELLISPLIT_NEURAL_PROGRESS_LOG_ENABLED` in `config.h` (1 per attivarlo, 0 per disattivarlo; richiede una nuova build). Quando è attivo, ogni istanza scrive `%TEMP%\IntelliSplit_NeuralProgress_<timestamp>_<instance>.csv` con indice candidato e confermato, percentuali sul numero di note FULL, delta tra eventi e flag `anomalous_jump` (delta oltre una nota o regressione). La UI mostra `ML READY + LOG` quando il log è pronto e `LOG ERROR` in caso di errore; gli eventuali record persi incrementano il contatore `warn`.

Il cursore Neural e l'assegnazione interpolata si verificano senza iPlug2:

```bat
cl /nologo /EHsc /std:c++17 /I . tests\NeuralSplitCursorTests.cpp /Fe:"%TEMP%\NeuralSplitCursorTests.exe"
"%TEMP%\NeuralSplitCursorTests.exe"
```

Il test copre il confine ricavato dai riferimenti LEFT/RIGHT aggiornato subito anche con `RESIST.` attiva, la scelta della mano ai due lati del cursore, il limite di spostamento imposto da `RESIST.` durante l'interpolazione incerta, il seguito di target di traiettoria successivi e i limiti Min/Max. `NeuralInferenceWorkerTests.cpp` copre anche allineamenti ripetuti che concordano sulla mano e le stime del confine derivate dalle note successive nel FULL.

I fixture di regressione in `tests\fixtures\midi` sono raggruppati dal prefisso del brano e dal suffisso `_LEFT`, `_RIGHT` o `_FULL`. La verifica automatica individua tutti i gruppi e controlla che ciascuno abbia i tre template e file MIDI validi:

```bat
python -m unittest discover -s tests -p test_midi_regression_fixtures.py
```

Il routing Neural ritarda Note On/Off in base al controllo 0-100 ms. Se il matcher perde un allineamento mantiene la traiettoria dell'ultima posizione tracciata; se il worker non risponde entro la scadenza, l'evento ritardato riusa la traiettoria disponibile con la resistenza attiva anche sul routing. Senza una traiettoria, l'assegnazione usa gli ultimi riferimenti classificati. Il cursore diventa rosso durante l'interpolazione. La verifica end-to-end di output MIDI con questi fixture richiede ancora una DAW; i preset includono i parametri e i byte del modello sequenziale.

## Contratto feature
Test C++ standalone del contratto feature:

```bat
cl /nologo /EHsc /std:c++17 /I . /c tests\MidiFeatureExtractorTests.cpp /Fo"%TEMP%\MidiFeatureExtractorTests.obj"
cl /nologo /EHsc /std:c++17 /I . /c MidiTrainingCapture.cpp /Fo"%TEMP%\MidiTrainingCapture.obj"
cl /nologo /EHsc /std:c++17 /I . /c MidiFeatureExtractor.cpp /Fo"%TEMP%\MidiFeatureExtractor.obj"
link /nologo "%TEMP%\MidiFeatureExtractorTests.obj" "%TEMP%\MidiTrainingCapture.obj" "%TEMP%\MidiFeatureExtractor.obj" /OUT:"%TEMP%\MidiFeatureExtractorTests.exe"
"%TEMP%\MidiFeatureExtractorTests.exe"
```

Il contratto Python in `ml\feature_contract.py` replica l'ordine delle feature C++; i test si eseguono con `python -m unittest discover -s tests -p test_feature_contract.py`. `python -m ml.generate_synthetic_data C:\temp\synthetic.csv` genera dati giocattolo per verificare il formato, non rappresentativi di pianisti né usati dal matcher Neural attivo.

## Verifiche recenti
La build Windows Release x64 della soluzione e i test standalone C++ del capture, dataset worker e matcher sequenziale sono riusciti. Il test reale dei MIDI Bach ha raggiunto il 100% delle 555 note del brano completo. Una prova in host resta da completare.
