# Decisioni architetturali

## Decisioni esistenti

### Decisione: iPlug2 come framework del plug-in
**Stato:** Esistente.
**Motivazione:** il progetto usa le classi iPlug2 Plugin e iGraphics e dispone di progetti/workflow iPlug2.
**Implicazioni:** l'integrazione della piattaforma dipende dal framework e richiede codice iPlug2 esterno.

### Decisione: Interfaccia indipendente per gli algoritmi di divisione
**Stato:** Implementata.
**Motivazione:** consentire di aggiungere implementazioni alternative senza accoppiare la logica di divisione a iPlug2, routing o UI.
**Implicazioni:** `IntelliSplit` usa `ISplitAlgorithm`; `DynamicSplitAlgorithm` conserva l'euristica originale e `SmoothedDynamicSplitAlgorithm` ne offre una variante selezionabile a runtime, limitando lo spostamento del centro a 0,5 semitoni per aggiornamento.

### Decisione: Due canali in uscita configurabili
**Stato:** Esistente.
**Motivazione:** parametri e vettori sono definiti per sinistra e destra.
**Implicazioni:** la modalità Mix richiede l'invio e il tracciamento della stessa nota su entrambi i canali.

### Decisione: Modello incluso nello stato iPlug2
**Stato:** Implementata. `PLUG_DOES_STATE_CHUNKS 1`.
**Implicazioni:** stato host e preset iPlug2 salvano parametri e modello sequenziale opzionale; i file `.isplitpreset` restano un formato portabile aggiuntivo.

### Decisione: Array MIDI fisso da 128 note
**Stato:** Esistente.
**Implicazioni:** la memoria è limitata e l'indice della divisione coincide direttamente con il numero della nota MIDI.

### Decisione: Pianificazione UI/decadimento a 60 FPS
**Stato:** Esistente.
**Implicazioni:** il decadimento è guidato da `PLUG_FPS` e il reset usa il conteggio dei campioni. Il comportamento può variare con sample rate e pianificazione dei blocchi.

### Decisione: Acquisizione supervisionata fuori dagli algoritmi di split
**Stato:** Approvata; infrastruttura iniziale implementata.
**Motivazione:** aggiungere l'apprendimento personalizzato senza alterare `DynamicSplitAlgorithm` o `SmoothedDynamicSplitAlgorithm`.
**Implicazioni:** `MidiTrainingCapture` riceve Note On/Off e CC64 dal callback MIDI e li etichetta con mano, sessione e timestamp in campioni tramite una coda SPSC a capacità fissa. La UI gestisce sessioni RIGHT/LEFT, export CSV e training nativo asincrono; `MidiTrainingDatasetWorker` estrae feature e addestra fuori dal callback, conservando fino a 20.000 esempi. Il plug-in salva il modello sequenziale nativo nei preset.

### Decisione: Contratto feature Neural versione 1
**Stato:** Superato dal contratto versione 2.
**Motivazione:** mantenere identiche le feature tra acquisizione C++ e training Python, includendo contesto delle note, durata e sustain.
**Implicazioni:** il contratto storico conteneva 388 valori; i modelli basati su questa versione non sono più caricabili.

### Decisione: Contesto sequenziale e trasposizione Neural versione 2
**Stato:** Implementato.
**Motivazione:** usare gli intervalli melodici e il ritmo recente per distinguere le mani anche quando un passaggio viene trasposto.
**Implicazioni:** il contratto di estrazione definisce 404 feature: 388 contestuali più gli intervalli relativi e i tempi degli ultimi otto Note On. L'ordine è coperto da test C++/Python; il matcher Neural runtime usa invece il modello sequenziale nativo e valuta le due storie candidate, una per mano.

### Decisione: Modello Neural sequenziale nativo
**Stato:** Implementata.
**Motivazione:** mantenere il matching Neural basato sul modello sequenziale generato dal plug-in, senza dipendenze runtime esterne né elaborazione nel callback audio.
**Implicazioni:** il modello sequenziale versionato viene caricato dal worker asincrono e confrontato con gli eventi MIDI in ingresso. Il routing Neural mantiene la latenza configurabile; una classificazione certa aggiorna immediatamente il confine LEFT/RIGHT, mentre in caso di incertezza o timeout `NeuralSplitCursor` interpola con la frizione di `RESIST.` e decide la mano usando il cursore effettivo.

## Decisioni proposte

### Proposta: Estrarre il motore MIDI
**Stato:** Non approvata.
**Modifica:** nuove classi di divisione e routing indipendenti da iPlug2.

### Proposta: Preservare l'identità degli eventi delle note
**Stato:** Non approvata.
**Modifica:** usare conteggi delle duplicazioni, ID delle note o record specifici per canale anziché vettori basati solo sul valore.

### Proposta: Memorizzare il routing per ogni Note On attiva
**Stato:** Non approvata.
**Modifica:** la Note Off leggerebbe il canale e la transposizione memorizzati anziché i valori correnti dei parametri.

### Proposta: Validare le combinazioni dei parametri
**Stato:** Non approvata.
**Modifica:** definire il comportamento per Min > Max e per la discordanza dell'intervallo di transposizione della UI.
