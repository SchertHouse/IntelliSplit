# Roadmap

## Stato attuale
- Implementato: shell iPlug2 del plug-in, GUI, euristica della divisione dinamica, routing sinistra/destra, transposizione, canali, reset e grafico dell'attività.
- Implementato: interfaccia `ISplitAlgorithm`, estrazione di `DynamicSplitAlgorithm` e test unitari indipendenti dell'euristica.
- Implementato: strategia `SmoothedDynamicSplitAlgorithm`, basata sull'euristica originale e con centro limitato a 0,5 semitoni per aggiornamento; selettore runtime e import/export validato dei preset `.isplitpreset`.
- Verificato: build Windows VST3 Debug x64 e test standalone per le strategie di divisione.
- Implementato: le Note On con velocity zero vengono trattate come Note Off.
- Implementato: infrastruttura iniziale di acquisizione supervisionata con coda SPSC, etichette RIGHT/LEFT, timestamp in campioni e cattura di Note On/Off e CC64; test standalone e build Windows VST3 Debug x64 superati.
- Implementato: contratto feature v2 C++/Python con storia sequenziale trasponibile, test di durata/sustain/duplicati e strumenti Python per generare dati sintetici e addestrare/esportare un classificatore ONNX con hold-out temporale e augmentation per trasposizione. Non è stato addestrato alcun modello su dati reali.
- Implementato: adattatore e worker d'inferenza ONNX CPU, caricamento modello validato, metadati di soglia, coda di scheduling Neural a latenza configurabile e fallback alla strategia tradizionale.
- Implementato: worker dataset fuori dal callback audio, acquisizione UI RIGHT/LEFT, pausa/ripresa, stop, routing diretto alla mano selezionata ed export CSV delle feature.
- Implementato: selettore runtime Neural, manopola latenza visibile solo in Neural e preset v2 con modello ONNX incorporato; il formato preset v1 resta importabile, ma i modelli con feature v1 devono essere riaddestrati.
- In corso: validazione del dataset/modello su dati pianistici reali e test della modalità Neural in host.
- Verificato: build Windows VST3 Debug x64 e build macOS AU Release universale (`arm64 x86_64`) in GitHub Actions.
- Documentato: architettura statica e rischi tecnici.
- Non verificato: caricamento e routing reale negli host, routing in Cantabile 4 e build macOS VST3.

## Priorità 1: Correttezza
1. Introdurre un'identità per nota o un contatore esplicito delle duplicazioni.
2. Conservare il canale in uscita originale e la transposizione per ogni evento di nota attiva.
3. Rifiutare le note MIDI trasposte fuori dall'intervallo 0-127.
4. Aggiungere uno stato esplicito di routing `sinistra/destra` che conservi i conteggi delle duplicazioni.
5. Aggiungere la validazione Min <= Max.

## Priorità 2: Verificabilità
1. Ampliare i test unitari deterministici per il comportamento di decadimento e i casi limite delle note.
2. Aggiungere test di integrazione dell'host o sequenze MIDI controllate.
3. Aggiungere casi di test per note bloccate e cambi di canale.

## Priorità 3: Tempo reale e concorrenza
1. Rimuovere o ridurre i mutex usati nei percorsi MIDI realtime.
2. Rimuovere, ove possibile, allocazioni dinamiche dai percorsi critici di elaborazione delle note.
3. Valutare la semantica temporale del flag globale All Notes Off dalla UI.
4. Verificare su host che snapshot e richieste di reset restino corretti sotto automazione e carico MIDI.

Completato nel codice UI: rimosso il worker di polling, il grafico riceve copie tramite snapshot atomici e `OnIdle`, le richieste di reset sono trasferite al DSP e i range dei controlli Min/Max/trasposizione corrispondono ai parametri.

## Priorità 4: Algoritmo
1. Definire e testare gli invarianti di Min/Max/Range.
2. Testare e calibrare i rami dei candidati della divisione.
3. Rendere indipendente il comportamento delle sovrapposizioni e delle duplicazioni dai valori `leftD/rightD`.
4. Rendere il comportamento del reset deterministico e verificabile.
5. Valutare uno smoothing di `splitMid` invece di assegnazioni forzate e improvvise.

## Priorità 5: UI
1. Aggiungere un'indicazione per Min/Max non valido.
2. Chiarire le unità di Reset e le modalità di priorità.
3. Migliorare la visualizzazione della divisione e dello stato delle mani.

## Priorità 6: macOS
1. Compilare VST3 e AU su un Mac reale.
2. Verificare gli output universali arm64/x86_64.
3. Verificare gli host AU e AUv3.
4. Risolvere esclusivamente gli errori di build/link riproducibili.

## Attività rinviate
- Il training nativo nel plug-in è integrato; restano da raccogliere e valutare dataset reali in host.
- Non esistono ancora metriche su pianisti non rappresentati nel training set; il modello va valutato con dati reali.
- Nessun test nell'host in questa fase.
- La nuova sincronizzazione UI non è ancora stata verificata in host macOS; serve una build e una prova AU/VST3 su Mac.

## Mantenimento della documentazione
Ogni modifica al comportamento, alle API, ai parametri, al build o alla compatibilità deve aggiornare i documenti italiani pertinenti nella stessa modifica. Le funzionalità devono essere indicate come complete solo dopo una verifica reale o una suite automatizzata pertinente.
