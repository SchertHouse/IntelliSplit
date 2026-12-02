# Algoritmo

## Modello implementato
Ogni numero di nota MIDI da 0 a 127 possiede un valore di attività in virgola mobile in `DynamicSplitAlgorithm::mActivity[note]`.

Il comportamento visivo previsto è una divisione dinamica influenzata dall'attività recente delle note. L'implementazione non mantiene mani separate come stimatori persistenti di tipo Kalman. Calcola due posizioni candidate della divisione dall'array delle attività e le combina con la posizione della nota e lo stato attivo delle duplicazioni.

Il selettore **ALGORITHM** permette di scegliere a runtime tra `Dynamic` (comportamento originale) e `Smooth Dynamic`. La selezione è un parametro del plug-in, quindi è salvata nello stato dell'host e nei preset `.isplitpreset`.

## Smooth Dynamic
Questa variante riusa i candidati, i vincoli delle note assegnate e la logica di assegnazione di `DynamicSplitAlgorithm`. La differenza è che una nuova posizione calcolata non sposta subito il centro: diventa un obiettivo e il centro lo raggiunge gradualmente, al massimo di 0,5 semitoni per aggiornamento DSP (circa 60 aggiornamenti al secondo). Questo limita i cambi rapidi mantenendo il comportamento musicale di base dell'algoritmo originale.

Il limite è applicato durante `Evolve`, quindi una singola Note On non provoca un salto del centro. Il parametro Decay Time continua a controllare soltanto l'attenuazione dell'attività, senza alterare la velocità massima del centro. Il reset esplicito a Init.Split rimane immediato.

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

In `ProcessBlock`, se `ISplitAlgorithm::IsJustReset()` è falso, `HasHeldNotes()` è falso e `delayTime <= blockEnd`, l'algoritmo viene resettato a Init.Split.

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
