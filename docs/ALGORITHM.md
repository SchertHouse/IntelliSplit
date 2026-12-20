# Algoritmo

## Modello implementato
Ogni numero di nota MIDI da 0 a 127 possiede un valore di attività in virgola mobile in `DynamicSplitAlgorithm::mActivity[note]`.

Il comportamento visivo previsto è una divisione dinamica influenzata dall'attività recente delle note. L'implementazione non mantiene mani separate come stimatori persistenti di tipo Kalman. Calcola due posizioni candidate della divisione dall'array delle attività e le combina con la posizione della nota e lo stato attivo delle duplicazioni.

Il selettore **ALGORITHM** permette di scegliere a runtime tra `Dynamic` (comportamento originale), `Smooth Dynamic` e `Neural`. La selezione è un parametro del plug-in, quindi è salvata nello stato dell'host e nei preset `.isplitpreset`.
Durante l'elaborazione viene evoluta solo la modalità attiva; il cambio di modalità ripulisce lo stato dell'algoritmo precedentemente attivo senza far avanzare gli altri.

Pitch Bend e Modulation Wheel seguono lo stesso routing MIDI in tutte e tre le modalità e non cambiano l'algoritmo di assegnazione; il dettaglio è descritto in [MIDI_ROUTING.md](./MIDI_ROUTING.md).

## Neural
Neural usa `NeuralSequenceMatcher` e `NeuralInferenceWorker` per allineare il FULL registrato alle sequenze RIGHT e LEFT. La UI acquisisce una sessione per ciascun ruolo; il worker normalizza il tempo a partire dalla prima Note On di ogni sessione e conserva l'ordine acquisito quando più note condividono un timestamp. Il FULL di training viene etichettato allineando pitch, timing relativo, durata e velocità ai due template. In riproduzione, l'allineamento locale tollera note mancanti o aggiunte, scarti di pitch fino a tre semitoni e riordini entro gruppi di note con onset ravvicinati (finestra di 15 ms). La ricerca resta vincolata al cursore e può saltare al massimo 24 note target per un match; pitch e profilo temporale continuano a distinguere passaggi ripetuti. Il cursore di training e quello candidato descrivono rispettivamente il progresso confermato e l'ultima nota candidata. Con GLOBAL attivo, dopo tre eventi non allineati il recupero confronta le ultime otto Note On con finestre target da sei a dieci note tramite allineamento dinamico: ammette fino a due inserimenti e due omissioni, scarti di pitch fino a tre semitoni e variazioni di tempo stimate dagli intervalli fra le note allineate. Se le migliori posizioni candidate sono ambigue, il recupero non classifica la nota. Senza GLOBAL non effettua questo riallineamento. Un singolo trio di registrazioni non crea un classificatore generale: il modello usa il FULL etichettato come riferimento e tollera variazioni della stessa esecuzione/brano. Se l'allineamento è incerto, non c'è un modello o il worker supera la scadenza, il routing non invoca Dynamic/Smooth: usa il cursore interpolato tra gli ultimi riferimenti RIGHT/LEFT riconosciuti e assegna LEFT sotto il cursore, RIGHT sul cursore o sopra.

Per una riproduzione composta da un solo take LEFT o RIGHT, il matcher confronta anche le sequenze FULL filtrate per mano. Se, in una finestra iniziale di otto Note On, l'allineamento FULL resta quasi fermo mentre avanza chiaramente una sola sequenza filtrata, le note successive vengono assegnate a quella mano. In questo modo le note dell'altra mano, assenti dal playback, non bloccano l'allineamento; l'analisi aggiuntiva si interrompe quando il cursore FULL avanza sufficientemente.

Il LED accanto alla manopola LATENCY segnala per circa 1,5 secondi un matching incerto in giallo o una scadenza in rosso; in entrambi i casi la nota viene assegnata tramite interpolazione.

Il training mostra la percentuale di Note On del FULL allineate alle sequenze RIGHT/LEFT. Nuove esecuzioni dello stesso brano possono differire nel tempo, nell'ordine delle note simultanee e in alcune note; il modello resta specifico al materiale acquisito e non garantisce il riconoscimento di brani diversi. Quando una nota è classificata con certezza, il cursore si aggiorna subito al confine ricavato dagli ultimi riferimenti LEFT/RIGHT, senza frizione. Durante l'incertezza, il matcher stima il confine dai prossimi punti LEFT/RIGHT della sequenza FULL (entro una finestra locale di 16 note), così il target evolve con l'avanzamento del brano; `RESIST.` limita ogni passo da 0,5 a 0,05 semitoni, mentre a 0% il cursore raggiunge subito il target. Il routing usa la posizione effettiva raggiunta dal cursore. Se il matcher perde un allineamento, riusa la traiettoria dell'ultima posizione tracciata; senza una traiettoria disponibile restano validi gli ultimi riferimenti classificati. Il cursore diventa rosso durante l'interpolazione; il confine è limitato ai valori Min/Max configurati.

Nel grafico Neural mostra il marcatore dello split insieme alle note instradate a LEFT in azzurro e a RIGHT in rosa, con legenda. Il marcatore diventa rosso quando il routing usa l'interpolazione. Le barre restano al livello massimo mentre la nota è tenuta e decadono dopo il Note Off secondo `DECAY TIME`.

## Smooth Dynamic
Questa variante riusa i candidati, i vincoli delle note assegnate e la logica di assegnazione di `DynamicSplitAlgorithm`. La differenza è che una nuova posizione calcolata diventa un obiettivo. Con `RESIST.` maggiore di 0, il centro lo raggiunge gradualmente, con un passo massimo compreso tra 0,5 e 0,05 semitoni per aggiornamento DSP (circa 60 aggiornamenti al secondo). In modalità Neural il limite vale solo durante l'interpolazione incerta; una classificazione certa aggiorna subito il cursore.

Il limite configurabile è applicato durante `Evolve`, quindi una singola Note On non provoca un salto del centro. A `RESIST.` 0% il limite è disabilitato e il centro raggiunge il target al successivo aggiornamento; aumentando la resistenza, il passo massimo scende gradualmente da 0,5 fino a 0,05 semitoni. `DECAY TIME` controlla il decadimento delle barre in tutte le modalità. Il reset esplicito a Init.Split rimane immediato.

## Attività della tastiera
- `ISplitAlgorithm::NoteOn` imposta l'attività della nota a 1.
- `ISplitAlgorithm::Evolve` viene eseguito da `ProcessBlock` circa una volta per aggiornamento `PLUG_FPS`.
- `DynamicSplitAlgorithm` attenua verso zero le note rilasciate.
- Quando un valore di attività scende sotto 0.5, la nota viene rimossa dai vincoli dinamici sinistro e destro.
- `Utils::Smooth` porta esattamente a zero i valori inferiori a 0.01.

Lo stesso valore della tastiera viene azzerato per le note in decadimento e non viene inizializzato da un decadimento separato per nota tenuta.

## Formula dello smoothing
`UPDATE_FREQ = 1000 / PLUG_FPS`, in millisecondi.

Per il parametro Smooth `T`:

`iterations = T / UPDATE_FREQ`

`p = 1 - threshold^(1 / iterations)`

Se `T = 0`, `ComputeSmoothingP` restituisce 1 e le note rilasciate decadono immediatamente.

Decadimento:

`mActivity[note] = mActivity[note] * (1 - p)`

La funzione threshold quantizza a zero i valori finali inferiori a 0.01.

## Candidati della divisione sinistra/destra
`DynamicSplitAlgorithm::ComputeCandidateSplit(activity, fromLeft)` scansiona:
- da sinistra a destra per `lSplit`;
- da destra a sinistra per `rSplit`.

Per ogni valore non nullo accumula `weightedSum += value * key` e `weightTotal += value`.

Se un valore è uguale a `1`, la scansione si ferma su quella nota e `borderKey` assume il valore della nota.

Senza una nota massima:

`result = borderEdge + direction * (handRange - |weightedMean - borderEdge|)`

dove `handRange = Range + 1` nella direzione sinistra oppure `Range` nella direzione destra.

Senza peso significativo:

`result = borderEdge + direction * handRange`

L'implementazione effettiva differisce tra sinistra e destra e va considerata un'euristica locale personalizzata, non una media ponderata convenzionale.

## Assegnazione della mano
`DynamicSplitAlgorithm::ProcessNoteOn` combina i candidati, la nota in ingresso, i vincoli delle assegnazioni precedenti e i limiti.
Pseudo-codice:

```text
lSplit = ComputeCandidateSplit(activity, left)
rSplit = ComputeCandidateSplit(activity, right)

if note >= splitMid:
    splitMid = rSplit
else if note <= splitMid:
    splitMid = lSplit

if not reset:
    krange = Range
    if rSplit - lSplit >= 0:
        splitMid = midpoint(lSplit, rSplit)
    else if rSplit-lSplit > -Range and recent activity brackets the note:
        splitMid = note + 1
        doubleNote = true

if left dynamic notes exist:
    splitMid = max(max(left dynamic notes), splitMid)
if right dynamic notes exist:
    splitMid = min(min(right dynamic notes), splitMid)

clamp splitMid to [Min.Range, Max.Range]
```

Nel caso `note >= splitMid`, `rSplit` aggiorna il candidato; nel caso `note <= splitMid`, `lSplit` aggiorna il candidato.

## Range
`Range` è registrato da 0 a 24 ed è incorporato nell'offset dei candidati della divisione e nella soglia del ramo duplicazione/bracket.

Non è un limite assoluto minimo/massimo diretto per entrambe le mani. L'unità effettiva corrisponde alle unità del controller, quindi semitoni/note.

## Min/Max
I limiti dei parametri sono indipendenti e compresi tra 0 e 127.

Il codice applica concettualmente prima il limite Min e poi il limite Max. Con Min > Max, l'ordine dei rami può lasciare `splitMid == Min`, violando il limite superiore Max. Questa configurazione è attualmente possibile tramite i parametri numerici.

## Init.Split
`kSplit` è inizializzato a 63 (`127/2`) e registrato da 0 a 127.

L'assegnazione del reset è `mSplitPoint = kSplit`. Il DSP pubblica il nuovo stato nel mailbox atomico della UI; `OnIdle` lo inoltra al grafico con `SendControlMsgFromDelegate`.

Cambiare Init.Split richiede la cancellazione del reset tramite un flag atomico; il DSP consuma la richiesta e applica il nuovo valore quando si verifica la condizione di reset.

## Reset
A ogni Note Off, `IntelliSplit` calcola `delayTime = mCurrentSample + Reset_ms * sampleRate`.

In `ProcessBlock`, le modalità Dynamic/Smooth richiedono `ISplitAlgorithm::IsJustReset()` falso e nessuna nota tenuta; Neural usa le assegnazioni MIDI attive e una richiesta di reset pendente dopo Note Off. Quando il ritardo scade, il cursore viene riportato a Init.Split e i riferimenti LEFT/RIGHT vengono azzerati.

Il reset è quindi basato sull'attività nella timeline dei campioni attivi, non sull'orologio reale. È a singolo passo e non viene animato progressivamente.

## Priorità
Il parametro dei pulsanti `kButtonGroup` usa valori normalizzati:
- SX: 0.0
- Mix: 0.5
- DX: 1.0

Il valore intero interno è -1, 0 o 1:
- SX: solo sinistra
- Mix: entrambe le mani
- DX: solo destra

Nell'assegnazione delle mani il ramo `splitType` è coerente con una sola modalità corrente. In Mix una nota può essere inviata a entrambe le mani; alla Note Off successiva il codice invia Off a entrambe e rimuove il valore da ciascun vettore.

## Limitazioni
- Il parametro di modalità non è dichiarato esclusivo tramite parametro radio oltre il comportamento della UI.
- L'algoritmo combina vincoli dinamici e forzati della divisione senza un modello di stato formale.
- Smooth a 0 produce un decadimento immediato; `ComputeSmoothingP` lo gestisce esplicitamente.
- Il ramo `if (rSplit-lSplit >=0)` impedisce al ramo successivo di essere negativo, quindi il ramo delle sovrapposizioni inferiori non è raggiungibile quando la prima condizione è vera, pur potendo essere rilevante in caso contrario.
- Il ramo `doubleNote` invia una nota a entrambe le mani.
