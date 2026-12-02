# Architettura

## Responsabilità dei componenti

### IntelliSplit
`IntelliSplit` è l'adattatore iPlug2 del plug-in. Possiede:
- registrazione dei parametri;
- disposizione dei controlli grafici;
- ingresso/uscita MIDI;
- trasferimento sicuro degli snapshot DSP alla UI;
- tempistica del reset.

Converte i parametri iPlug2 in `SplitParameters`, inoltra gli eventi di nota all'algoritmo e traduce `HandAssignment` negli invii MIDI e nei canali configurati.

### Algoritmi di divisione
`ISplitAlgorithm` definisce l'interfaccia indipendente dal framework per Note On/Off, evoluzione dell'attività, reset, punto di divisione e lettura dell'attività per il grafico.

`DynamicSplitAlgorithm` implementa l'euristica attuale. Possiede attività delle 128 note, stato tenuto/rilasciato e vincoli delle note assegnate dinamicamente. Non dipende da iPlug2 né decide canali, trasposizioni o modalità SX/Mix/DX.

`SmoothedDynamicSplitAlgorithm` riusa l'euristica dinamica originale e limita a 0,5 semitoni per aggiornamento DSP lo spostamento del centro verso il nuovo obiettivo. Il parametro `kAlgorithm` seleziona la strategia dal menu UI; la richiesta viene applicata sul thread DSP. Cambiare strategia rilascia eventuali note attive prima di azzerare lo stato.

Per aggiungere una strategia, si implementa `ISplitAlgorithm`, la si registra nell'array delle istanze in `IntelliSplit` e nell'enum visualizzato dal selettore. Parametri, routing MIDI e UI restano disaccoppiati dalla logica dell'algoritmo.

### IBarGraphControl
Il controllo possiede una copia UI dell'attività e ridisegna 128 barre più un marcatore della divisione. Il DSP pubblica uno snapshot attraverso campi atomici lock-free; `OnIdle`, sul thread principale, lo invia al controllo con `SendControlMsgFromDelegate`. Il controllo non legge direttamente l'algoritmo.

### ThreadSafeVector
`ThreadSafeVector` memorizza le assegnazioni attive alle mani (`left`, `right`) usate dal routing MIDI. Ogni operazione è protetta da mutex.

### Utils
`Utils::ComputeSmoothingP` converte il tempo Smooth visibile in un coefficiente di decadimento per aggiornamento. `Utils::Smooth` applica un decadimento esponenziale lineare verso zero e quantizza i valori inferiori a 0.01.

## Flusso degli eventi
`Ingresso MIDI -> IntelliSplit::ProcessMidiMsg -> ISplitAlgorithm -> assegnazione mano -> transposizione/canale -> SendMidiMsg`

Flusso aggiuntivo:
- `ProcessBlock` richiama periodicamente `ISplitAlgorithm::Evolve` per il decadimento.
- Una Note Off avvia la temporizzazione dell'inattività.
- ProcessBlock ripristina il punto di divisione a `Init.Split` dopo l'assenza di note attive e trascorso il ritardo di reset.
- Gli eventi UI possono inviare All Notes Off e aggiornare lo stato condiviso dei parametri.

## Interazione DSP/UI/parametri
I parametri sono registrati nella base iPlug2 `Plugin` tramite `GetParam(...)->Init...`.
I controlli UI usano direttamente gli ID dei parametri. Le azioni dei pulsanti chiamano `SetNormalized` su `kButtonGroup`.
Il grafico non è un normale controllo parametro; è collegato con il tag `kBarGraphControl`.
`OnIdle` trasferisce al controllo l'ultimo snapshot DSP solo quando cambia. `OnUIOpen` richiede una sincronizzazione iniziale; non viene creato un worker thread. Le richieste di cancellazione del reset sono accodate con un flag atomico e applicate dal DSP.

## Stato
Lo stato DSP include:
- ciascun algoritmo registrato: attività, punto di divisione, note tenute/rilasciate e stato di assegnazione specifico
- `IntelliSplit`: vettori delle note attive per il routing, mappatura dal canale di ingresso all'ultima nota e temporizzazione del reset

Lo stato UI include i valori visivi dei pulsanti e i vecchi valori dei canali usati per emettere All Notes Off.
Il controllo del grafico conserva la propria copia di activity e marker; non mantiene riferimenti ai dati mutabili dell'algoritmo.

## Decisioni architetturali
Decisioni confermate:
- iPlug2 possiede integrazione del plug-in e infrastruttura di parametri/preset.
- La divisione dinamica è implementata come strategia indipendente da iPlug2 tramite `ISplitAlgorithm`.
- `DynamicSplitAlgorithm` resta la scelta predefinita; `SmoothedDynamicSplitAlgorithm` è selezionabile a runtime.
- I preset portabili `.isplitpreset` serializzano in testo tutti i parametri e vengono validati integralmente prima dell'importazione.
- Lo stato dell'assegnazione alle mani è mantenuto fuori dall'array delle attività.
- UI e routing MIDI condividono stato mutabile del plug-in.
- Le modifiche UI possono inviare direttamente MIDI all'host.

## Critiche architetturali
- `IntelliSplit` continua a contenere routing MIDI, callback UI, trasferimento degli snapshot e gestione parametri; il calcolo della divisione è stato estratto e può essere testato senza iPlug2.
- La registrazione delle strategie e le etichette del menu sono elenchi statici da aggiornare insieme quando si aggiunge un algoritmo.
- Le note duplicate sono rappresentate da vettori basati solo sul valore, perdendo identità ed ordine degli eventi.
- Il flag globale per All Notes Off proveniente dalla UI è atomico per evitare data race, ma può ancora avere ambiguità temporali tra eventi ravvicinati.
