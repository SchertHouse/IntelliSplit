# Architettura

## Responsabilità dei componenti

### IntelliSplit
`IntelliSplit` è l'adattatore iPlug2 del plug-in. Possiede:
- registrazione dei parametri;
- disposizione dei controlli grafici;
- ingresso/uscita MIDI;
- trasferimento sicuro degli snapshot DSP alla UI;
- tempistica del reset.

Converte i parametri iPlug2 in `SplitParameters`; in Dynamic/Smooth inoltra gli eventi all'algoritmo, mentre Neural usa matcher e cursore interpolato. Traduce la mano risultante negli invii MIDI e nei canali configurati.
`ProcessMidiMsg` inoltra Note On, Note Off e CC64 all'acquisizione supervisionata; quando una mano è selezionata per l'acquisizione, le note e il sustain sono instradati direttamente al relativo canale d'uscita.

### Acquisizione per addestramento
`MidiTrainingCapture` assegna a ogni evento acquisito timestamp in campioni, mano etichettata e ID di sessione. La coda SPSC ha capacità fissa di 8192 eventi; `ProcessMidiMsg` è il produttore e non esegue lock o allocazioni. L'API consente di iniziare, mettere in pausa, riprendere e terminare una sessione.

La UI offre acquisizione RIGHT/LEFT/FULL, pausa/ripresa, stop, export CSV e caricamento CSV. Durante la pausa non vengono etichettati nuovi Note On, ma Note Off e CC64 continuano a raggiungere l'estrattore per mantenere coerente lo stato delle note.

`MidiTrainingDatasetWorker` drena la coda su un thread dedicato. Mantiene due template sequenziali RIGHT/LEFT e una sequenza FULL acquisita suonando il brano completo. Il pulsante TRAIN allinea il FULL alle due sequenze, assegna a ogni Note On la mano corrispondente e serializza un modello binario `NeuralSequenceModel`. Il modello viene caricato tramite `NeuralInferenceWorker` e salvato negli stati/preset iPlug2 e nei file `.isplitpreset` insieme ai parametri.

`NeuralSequenceMatcher` conserva la sequenza FULL etichettata e confronta le finestre locali del playback con il modello. Il training normalizza il tempo per sessione e mantiene l'ordine acquisito nei pareggi temporali. Il playback avanza solo alla prossima nota FULL attesa; le note non corrispondenti restano incerte invece di provocare salti locali. Quando GLOBAL è attivo, dopo più eventi non allineati può recuperare tramite una ricerca su finestra. Il matcher restituisce anche una stima del confine futuro dai prossimi punti LEFT/RIGHT. Se la nota è classificata con certezza, `NeuralSplitCursor` aggiorna immediatamente il confine dagli ultimi riferimenti LEFT/RIGHT; durante l'incertezza segue la traiettoria con `RESIST.` e assegna la nota in base al cursore effettivo.

Il modello sequenziale è un formato binario dedicato. I modelli Neural precedenti basati sulle feature v1/v2 non sono compatibili.

`NeuralInferenceWorker` consuma gli eventi MIDI fuori dal callback audio e restituisce le classificazioni in una coda SPSC. Le note accodate in `IntelliSplit` vengono instradate alla scadenza configurabile (0-100 ms); in assenza di una classificazione il routing interpola sul DSP, usando il cursore anche per decidere la mano.

### Algoritmi di divisione
`ISplitAlgorithm` definisce l'interfaccia indipendente dal framework per Note On/Off, evoluzione dell'attività, reset, punto di divisione e lettura dell'attività per il grafico.

`DynamicSplitAlgorithm` implementa l'euristica attuale. Possiede attività delle 128 note, stato tenuto/rilasciato e vincoli delle note assegnate dinamicamente. Non dipende da iPlug2 né decide canali, trasposizioni o modalità SX/Mix/DX.

`SmoothedDynamicSplitAlgorithm` riusa l'euristica dinamica originale e limita a 0,5 semitoni per aggiornamento DSP lo spostamento del centro verso il nuovo obiettivo. Il parametro `kAlgorithm` seleziona la strategia dal menu UI; la richiesta viene applicata sul thread DSP. Cambiare strategia rilascia eventuali note attive prima di azzerare lo stato.

Per aggiungere una strategia, si implementa `ISplitAlgorithm`, la si registra nell'array delle istanze in `IntelliSplit` e nell'enum visualizzato dal selettore. Parametri, routing MIDI e UI restano disaccoppiati dalla logica dell'algoritmo.

### IBarGraphControl
Il controllo possiede una copia UI dell'attività e ridisegna 128 barre più un marcatore della divisione. Nelle modalità tradizionali mostra l'attività dell'algoritmo e il marcatore dello split; in Neural mostra envelope separati per le note LEFT/RIGHT che decadono secondo `DECAY TIME`. Il marcatore è rosso durante l'interpolazione e ciano altrimenti. Il DSP pubblica uno snapshot attraverso campi atomici lock-free; `OnIdle`, sul thread principale, lo invia al controllo con `SendControlMsgFromDelegate`. Il controllo non legge direttamente l'algoritmo.

### MidiRoutingLedger
`MidiRoutingLedger` conserva in FIFO le destinazioni dei Note On per abbinare i Note Off, gestisce note duplicate e rilascio selettivo di una mano. Usa capacità fissa e non acquisisce lock nel percorso DSP.

### Persistenza dello stato
`IntelliSplitState.cpp` contiene serializzazione dello stato host e lettura/scrittura dei preset `.isplitpreset`, separandole dal routing e dalla costruzione della UI in `IntelliSplit.cpp`.

### Utils
`Utils::ComputeSmoothingP` converte il tempo Smooth visibile in un coefficiente di decadimento per aggiornamento. `Utils::Smooth` applica un decadimento esponenziale lineare verso zero e quantizza i valori inferiori a 0.01.

## Flusso degli eventi
`Ingresso MIDI -> IntelliSplit::ProcessMidiMsg -> acquisizione opzionale`

Il flusso di routing ordinario resta:
`Ingresso MIDI -> IntelliSplit::ProcessMidiMsg -> ISplitAlgorithm -> assegnazione mano -> transposizione/canale -> SendMidiMsg`

Flusso aggiuntivo:
- `ProcessBlock` richiama periodicamente `ISplitAlgorithm::Evolve` per il decadimento.
- In modalità Neural Note On/Off passano per una coda audio a capacità fissa e vengono emesse con la latenza configurata; la feature extraction e l'inferenza restano fuori dal thread audio.
- Risultati incerti, mancanti o fuori tempo vengono instradati dal cursore interpolato sul DSP; `RESIST.` limita il passo del cursore e quindi influenza anche la mano assegnata. I risultati certi aggiornano invece il confine immediatamente, senza frizione.
- Una Note Off avvia la temporizzazione dell'inattività.
- ProcessBlock ripristina il punto di divisione a `Init.Split` dopo l'assenza di note attive e trascorso il ritardo di reset.
- Gli eventi UI possono inviare All Notes Off e aggiornare lo stato condiviso dei parametri.

## Interazione DSP/UI/parametri
I parametri sono registrati nella base iPlug2 `Plugin` tramite `GetParam(...)->Init...`.
I controlli UI usano direttamente gli ID dei parametri. Le azioni dei pulsanti chiamano `SetNormalized` su `kButtonGroup`.
Il grafico non è un normale controllo parametro; è collegato con il tag `kBarGraphControl`.
`OnIdle` trasferisce al grafico l'ultimo snapshot DSP solo quando cambia, aggiorna il display della cattura e mostra gli errori asincroni di caricamento modello. `OnUIOpen` richiede una sincronizzazione iniziale. I worker di dataset e inferenza sono separati dal percorso DSP. Le richieste di cancellazione del reset e il reset del routing durante la cattura sono accodati con flag atomici e applicati dal DSP.

## Stato
Lo stato DSP include:
- ciascun algoritmo registrato: attività, punto di divisione, note tenute/rilasciate e stato di assegnazione specifico
- `IntelliSplit`: vettori delle note attive per il routing, cursore Neural e suoi riferimenti LEFT/RIGHT, temporizzazione del reset
- `MidiTrainingCapture`: stato atomico della sessione e coda SPSC preallocata per gli eventi etichettati
- `MidiTrainingDatasetWorker`: thread consumatore, template RIGHT/LEFT, sequenza FULL e contatori atomici
- `NeuralInferenceWorker`: coda eventi/risultati SPSC, matcher sequenziale e stato di caricamento modello
- `NeuralSequenceMatcher`: sequenza FULL etichettata, finestra locale e cursore di allineamento

Lo stato UI include i valori visivi dei pulsanti e i vecchi valori dei canali usati per emettere All Notes Off.
Il controllo del grafico conserva la propria copia di activity e marker; non mantiene riferimenti ai dati mutabili dell'algoritmo.

## Decisioni architetturali
Decisioni confermate:
- iPlug2 possiede integrazione del plug-in e infrastruttura di parametri/preset.
- La divisione dinamica è implementata come strategia indipendente da iPlug2 tramite `ISplitAlgorithm`.
- `DynamicSplitAlgorithm` resta la scelta predefinita; `SmoothedDynamicSplitAlgorithm` è selezionabile a runtime.
- I preset `.isplitpreset` salvano tutti i parametri e incorporano il modello sequenziale attivo.
- Lo stato dell'assegnazione alle mani è mantenuto fuori dall'array delle attività.
- UI e routing MIDI condividono stato mutabile del plug-in.
- Le modifiche UI possono inviare direttamente MIDI all'host.

## Critiche architetturali
- `IntelliSplit` continua a contenere routing MIDI, callback UI, trasferimento degli snapshot e gestione parametri; il calcolo della divisione è stato estratto e può essere testato senza iPlug2.
- La registrazione delle strategie e le etichette del menu sono elenchi statici da aggiornare insieme quando si aggiunge un algoritmo.
- Le note duplicate sono rappresentate da vettori basati solo sul valore, perdendo identità ed ordine degli eventi.
- Il flag globale per All Notes Off proveniente dalla UI è atomico per evitare data race, ma può ancora avere ambiguità temporali tra eventi ravvicinati.
