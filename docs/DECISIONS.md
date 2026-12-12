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

### Decisione: Nessun state chunk
**Stato:** Esistente. `PLUG_DOES_STATE_CHUNKS 0`.
**Implicazioni:** lo stato dell'host usa i parametri iPlug2; l'import/export manuale usa inoltre file `.isplitpreset` versionati e validati.

### Decisione: Array MIDI fisso da 128 note
**Stato:** Esistente.
**Implicazioni:** la memoria è limitata e l'indice della divisione coincide direttamente con il numero della nota MIDI.

### Decisione: Pianificazione UI/decadimento a 60 FPS
**Stato:** Esistente.
**Implicazioni:** il decadimento è guidato da `PLUG_FPS` e il reset usa il conteggio dei campioni. Il comportamento può variare con sample rate e pianificazione dei blocchi.

### Decisione: Acquisizione supervisionata fuori dagli algoritmi di split
**Stato:** Approvata; infrastruttura iniziale implementata.
**Motivazione:** aggiungere l'apprendimento personalizzato senza alterare `DynamicSplitAlgorithm` o `SmoothedDynamicSplitAlgorithm`.
**Implicazioni:** `MidiTrainingCapture` riceve Note On/Off e CC64 dal callback MIDI e li etichetta con mano, sessione e timestamp in campioni tramite una coda SPSC a capacità fissa. La UI gestisce sessioni RIGHT/LEFT, export CSV e training nativo asincrono; `MidiTrainingDatasetWorker` estrae feature e addestra fuori dal callback, conservando fino a 20.000 esempi. Il plug-in mantiene compatibilità con modelli ONNX esterni e salva il modello nativo nei preset.

### Decisione: Contratto feature Neural versione 1
**Stato:** Superato dal contratto versione 2.
**Motivazione:** mantenere identiche le feature tra acquisizione C++ e training Python, includendo contesto delle note, durata e sustain.
**Implicazioni:** il contratto storico conteneva 388 valori; i modelli basati su questa versione non sono più caricabili.

### Decisione: Contesto sequenziale e trasposizione Neural versione 2
**Stato:** Implementato.
**Motivazione:** usare gli intervalli melodici e il ritmo recente per distinguere le mani anche quando un passaggio viene trasposto.
**Implicazioni:** 404 feature: 388 contestuali più gli intervalli relativi e i tempi degli ultimi otto Note On. Il worker valuta due storie candidate, una per mano; il training applica trasposizioni casuali fino a ±12 semitoni. Modelli nativi e ONNX devono dichiarare feature v2.

### Decisione: Modelli Neural nativi e ONNX su CPU
**Stato:** Implementata.
**Motivazione:** supportare modelli generati nel plug-in e modelli ONNX esportati dal trainer Python, senza dipendere da GPU o inferenze nel callback audio.
**Implicazioni:** il modello nativo versionato e ONNX condividono il contratto v2 a 404 feature e label order RIGHT,LEFT. L'ONNX richiede input float `[batch, 404]`, output float `[batch, 2]` e metadati feature versione 2; la soglia di confidenza è inclusa nei metadati. ONNX Runtime 1.22.0 viene scaricato dai workflow con controllo SHA256. Un worker CPU asincrono, routing Neural con fallback tradizionale e latenza configurabile sono integrati.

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
