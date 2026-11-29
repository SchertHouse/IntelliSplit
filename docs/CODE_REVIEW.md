# Revisione del codice

## Aspetti positivi
- Il plug-in registra i parametri iPlug2 in modo coerente.
- Il ciclo principale è relativamente compatto e opera su 128 posizioni di note.
- Il grafico a barre e l'array delle attività offrono feedback visivo.
- I contenitori personalizzati delle note attive usano protezione tramite mutex.
- I workflow di build fissano iPlug2 e dimostrano target Windows, VST3 macOS e AU macOS.
- Il progetto dichiara configurazioni Debug/Release/Tracer su Windows.

## Problemi confermati

### MIDI
- La velocity 0 non viene interpretata come Note Off.
- Il tracciamento delle note duplicate per numero non preserva retrigger/sovrapposizioni.
- Canale e transposizione della Note Off vengono ricalcolati anziché memorizzati.
- Poly Aftertouch non viene trasposto.
- `channelNote` non viene inizializzato.
- `computeTrans` può restituire `-1` e il valore non viene sempre rifiutato.
- Le variazioni di Program/Channel Aftertouch e Control Change vengono duplicate su entrambi i canali senza semantica documentata per mano.

### Algoritmo
- Min/Max possono essere configurati con valori non validi.
- Il reset si basa sul conteggio dei campioni ed è a singolo passo.
- Il ramo delle sovrapposizioni dopo il punto medio del candidato ha raggiungibilità limitata.
- Il routing Mix e lo stato delle duplicazioni sinistra/destra usano vettori basati solo sul valore.

### UI
- I cambi di canale emettono All Notes Off tramite lo stato UI, ma il flag globale `fromUI` è sensibile alla tempistica.
- Nessuna validazione UI impedisce Min > Max.
- I range UI di Min/Max e trasposizione sono ora allineati ai parametri.

### Tempo reale
- Nei callback MIDI sono presenti allocazioni dinamiche e operazioni sui vettori.
- Il grafico usa una copia UI aggiornata con snapshot atomici e messaggi da `OnIdle`; la prova in host resta da eseguire.

## Debito tecnico
- Il calcolo della divisione è estratto dietro `ISplitAlgorithm` e coperto da test standalone; l'adattatore iPlug2 mantiene routing e UI.
- I contenitori personalizzati espongono API bloccate e non bloccate.
- La modalità viene rappresentata in modo incoerente dalle costanti UI normalizzate e dai valori interi DSP.
- La sincronizzazione UI/DSP è separata dai callback del controllo; routing MIDI e parametri restano nell'adattatore.

## Valutazioni qualitative
- Architettura: **Migliorata** - il calcolo della divisione è disaccoppiato; routing MIDI e callback UI restano in `IntelliSplit`.
- Qualità C++: **Sufficiente** - stato chiaro ma con proprietà mista e problemi di const/thread safety.
- Manutenibilità: **Da migliorare** - implementazione centralizzata di oltre 500 righe e contenitori personalizzati.
- Separazione delle responsabilità: **Parziale** - algoritmi separati dal routing; UI e routing MIDI restano accoppiati all'adattatore.
- Correttezza MIDI: **Critica** - velocity 0, duplicazioni e identità del routing Off restano irrisolti.
- Affidabilità dell'algoritmo: **Da migliorare** - nessun invariante formale o verifica dal vivo.
- Prestazioni in tempo reale: **Sufficiente** - lavoro limitato sulla tastiera, ma mutex, allocazioni e thread UI richiedono revisione.
- Gestione dei parametri: **Sufficiente** - la registrazione iPlug2 è presente; resta la validazione di Min <= Max.
- UI: **Migliorata** - i range sono allineati e il grafico non legge più lo stato DSP direttamente; test in host ancora necessari.
- Compatibilità Windows: **Build verificata** - VST3 Release x64 compilato; prova nell'host non eseguita.
- Compatibilità macOS: **Non verificabile** - nessun Mac/build eseguito qui.
- Compatibilità VST3: **Build verificata** - l'esecuzione e il routing nell'host richiedono ancora test.
- Compatibilità AU: **Non verificabile**.
- Verificabilità: **Parziale** - l'algoritmo ha test standalone; il routing richiede ancora test nell'host.
- Documentazione: **Sufficiente** - il README è minimo; questa analisi fornisce ora documentazione tecnica.
