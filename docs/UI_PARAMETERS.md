# UI e parametri

| Parametro | UI | Intervallo/predefinito iPlug2 | Uso |
|---|---|---|---|
| kParamPSmooth | Manopola DECAY TIME | 0-10000 ms, 500 ms | Decadimento dell'attività nelle strategie Dynamic e Smooth Dynamic; non modifica le barre Neural |
| kCursorResistance | Manopola RESIST. (Smooth Dynamic e Neural) | 0-100%, 0% | Smooth Dynamic: limita il passo del cursore. Neural: limita il movimento durante l'interpolazione incerta; una classificazione certa aggiorna subito il confine LEFT/RIGHT |
| kParamRange | Manopola HAND REACH (ST) | 0-24 semitoni, 12 | Ampiezza di ricerca del confine di assegnazione |
| kAlgorithm | Selettore ALGORITHM | Dynamic (0), Smooth Dynamic (1), Neural (2) | Strategia di assegnazione delle mani |
| kNeuralLatency | Manopola LATENCY (solo Neural) | 0-100 ms, 10 ms | Ritardo massimo per l'inferenza asincrona; se scade, la nota viene assegnata usando il cursore interpolato |
| kGlobalSearch | Checkbox GLOBAL (solo Neural) | ON/OFF, ON | Abilita la ricerca globale della posizione intermedia quando il matching corrente perde affidabilità |

Il LED accanto a `NEURAL LATENCY` segnala per circa 1,5 secondi un matching incerto in giallo o una scadenza in rosso. In entrambi i casi la nota viene assegnata tramite interpolazione; il cursore rosso resta visibile finché l'interpolazione è in uso.

Il riepilogo di `TRAIN` mostra quante Note On del brano FULL sono state allineate alle sequenze RIGHT/LEFT.

Nel grafico `NOTE ACTIVITY`, Neural mostra il cursore dello split e colora le note instradate a sinistra in azzurro e quelle a destra in rosa; la legenda appare sul grafico. Una classificazione certa aggiorna subito il confine dagli ultimi riferimenti LEFT/RIGHT, senza frizione. In caso di incertezza, il target del cursore segue i prossimi punti LEFT/RIGHT della sequenza FULL e cambia con l'avanzamento del brano; se non c'è una traiettoria allineata usa gli ultimi riferimenti classificati. In questo stato `RESIST.` limita il passo del cursore e influenza il confine effettivo per l'assegnazione. Il cursore è rosso durante l'interpolazione. Le barre Neural usano un decadimento visivo fisso di 10 secondi dopo il rilascio, indipendente da `DECAY TIME`. Selezionando `Dynamic` o `Smooth Dynamic` tornano le barre tradizionali, con il decadimento impostato dalla manopola.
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

## Algoritmo e preset su file
Il menu `ALGORITHM` cambia strategia al successivo blocco/evento DSP. Se ci sono note tenute, il cambio le rilascia sui canali di uscita prima di azzerare lo stato interno, evitando note bloccate.

`SAVE` esporta tutti i parametri del plug-in in un file `.isplitpreset`; incorpora anche i byte del modello sequenziale, se caricato. `LOAD` valida parametri e modello prima di applicare i cambiamenti e non modifica lo stato se il file non è valido. Un caricamento rilascia prima le note sui canali correnti e azzera lo stato dell'algoritmo sul DSP. Lo stato nativo dell'host e i preset iPlug2 incorporano anch'essi il modello, se presente; uno stato senza modello è valido e cancella il modello attivo al ripristino.

Il pulsante `LOAD CSV` importa il CSV sequenziale esportato da `EXPORT CSV`; il file deve contenere righe RIGHT, LEFT e FULL e può essere usato direttamente con `TRAIN`. `CLEAR` elimina gli esempi acquisiti e il modello caricato, ma non i CSV esportati. Il modello viene conservato dentro il preset tramite `SAVE` e ripristinato tramite `LOAD`. `RIGHT` e `LEFT` avviano sessioni di acquisizione delle mani; `FULL` registra il brano completo da allineare; `PAUSE / RESUME`, `STOP` ed `EXPORT CSV` gestiscono la raccolta CSV.

## Decay Time
Registrato in millisecondi e controllato visivamente da `IVKnobControl`; determina il decadimento dell'attività in `Dynamic` e `Smooth Dynamic`. Le barre colorate della visualizzazione Neural hanno un decadimento fisso di 10 secondi.

## Hand Reach (ST)
Registrato in semitoni con un limite superiore di 24; utilizzato nei calcoli dei confini candidati e delle sovrapposizioni tra le mani.

## Cursor Resistance
Un valore maggiore riduce il passo massimo del cursore da 0,5 fino a 0,05 semitoni. In Smooth Dynamic si applica a ogni aggiornamento DSP; in Neural segue con la stessa frizione il target interpolato dalla traiettoria e cambia il confine effettivo usato per assegnare le note incerte.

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
Il repository abilita l'infrastruttura iPlug2 degli stati con `PLUG_DOES_STATE_CHUNKS 1`. Gli stati host e i preset iPlug2 salvano i parametri e, se presente, il modello sequenziale. I file `.isplitpreset` sono un formato portabile aggiuntivo, esplicitamente versionato, e comprendono tutti i parametri registrati e il modello.
