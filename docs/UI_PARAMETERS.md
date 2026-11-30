# UI e parametri

| Parametro | UI | Intervallo/predefinito iPlug2 | Uso |
|---|---|---|---|
| kParamPSmooth | Manopola DECAY TIME | 0-10000 ms, 500 ms | Tempo di decadimento dell'attività |
| kParamRange | Manopola HAND REACH (ST) | 0-24 semitoni, 12 | Ampiezza di ricerca del confine di assegnazione |
| kOutputMin | Casella Min | 0-127, 24 | Limite minimo della divisione |
| kOutputMax | Casella Max | 0-127, 108 | Limite massimo della divisione |
| kSplit | Casella INITIAL SPLIT POSITION | 0-127, 63 | Divisione iniziale e post-reset |
| kTimeReset | Manopola Reset | 0-10000 ms, 3000 ms | Ritardo di inattività prima del reset |
| kOutputChannelSx | Casella LEFT HAND CH | 1-16, 1 | Canale MIDI sinistro |
| kOutputChannelDx | Casella RIGHT HAND CH | 1-16, 2 | Canale MIDI destro |
| kOutputTrasSx | Casella Octave 1 | -10..10, 0 | Spostamento d'ottava della mano sinistra |
| kOutputTrasDx | Casella Octave 2 | -10..10, 0 | Spostamento d'ottava della mano destra |
| kButtonGroup | Pulsanti SX/Mix/DX | interno -1..1, normalizzato 0..1 | Priorità del routing |

Il plug-in ha una sola uscita MIDI: `LEFT HAND CH` e `RIGHT HAND CH` impostano i due canali usati per instradare le mani sulla stessa uscita. `DECAY TIME` e `HAND REACH (ST)` sono parametri globali condivisi; le ottave sono invece regolabili separatamente per mano.

## Decay Time
Registrato in millisecondi e controllato visivamente da `IVKnobControl`; determina il decadimento dell'attività delle note rilasciate.

## Hand Reach (ST)
Registrato in semitoni con un limite superiore di 24; utilizzato nei calcoli dei confini candidati e delle sovrapposizioni tra le mani.

## Min/Max
Sono due caselle indipendenti. Nessuna validazione impedisce visivamente `Min > Max`.

## Init.Split
Collegato direttamente a `kSplit`. Le richieste di cancellazione del reset vengono trasferite al DSP con un flag atomico; il DSP applica la richiesta nel proprio callback.

## Reset
Collegato direttamente a `kTimeReset`.

## Canali MIDI
I parametri dei canali contengono valori da 1 a 16. Il DSP li converte in 0-15 subito prima di costruire i messaggi MIDI iPlug2.

Entrambi i canali appartengono alla stessa uscita MIDI del plug-in. I gestori UI inviano All Notes Off sul vecchio canale e aggiornano `oldCh1`/`oldCh2`.

## Trasposizione
Le caselle `Octave 1` e `Octave 2` impostano uno spostamento d'ottava indipendente per ciascuna mano. Zero mantiene l'ottava di riferimento; ogni incremento o decremento sposta la nota di 12 semitoni. L'intervallo è da -10 a +10 ottave. Le note risultanti fuori dall'intervallo MIDI 0-127 non vengono inviate.

## Modalità dei pulsanti
`SX`, `Mix` e `DX` sono pulsanti ordinari. Le relative azioni aggiornano `kButtonGroup` e impostano esplicitamente i valori visivi degli altri pulsanti.

Il parametro `kButtonGroup` ha intervallo intero -1..1 e viene normalizzato a 0..1 per la UI. Le costanti normalizzate sono 0.0, 0.5 e 1.0.

## Sincronizzazione
I parametri sono posseduti da iPlug2 e possono essere automatizzati. I controlli UI chiamano `SetValueFromDelegate` durante l'inizializzazione del layout.

Il grafico riceve una copia dello snapshot DSP tramite `SendControlMsgFromDelegate` da `OnIdle`; non legge l'array dell'algoritmo e non viene aggiornato dal thread audio. All'apertura viene sincronizzato con l'ultimo snapshot disponibile o, prima del primo snapshot DSP, con `kSplit`.

I campi Min e Max espongono entrambi 0..127. L'intervallo è allineato al parametro; la validazione della relazione Min <= Max resta da implementare.

## Persistenza
Il repository abilita l'infrastruttura iPlug2 degli stati con `PLUG_DOES_STATE_CHUNKS 0`. Preset e persistenza dei parametri dipendono quindi dalla serializzazione e dall'automazione dei parametri iPlug2 anziché da codice personalizzato di stato.
