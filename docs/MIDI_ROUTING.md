# Routing MIDI

Il plug-in espone una sola uscita MIDI. `LEFT HAND CH` e `RIGHT HAND CH` selezionano due canali MIDI distinti sulla stessa uscita; non sono porte MIDI separate.

## Ingresso
`ProcessMidiMsg` gestisce Note On, Note Off, Poly Aftertouch, Control Change, Pitch Wheel, Channel Aftertouch e Program Change.
La build VST3 espone 16 canali MIDI in ingresso e in uscita, con parametri CC abilitati su tutti i canali.
Pitch Bend e Modulation Wheel vengono instradati nello stesso modo qualunque algoritmo sia selezionato. In modalità Neural questi controller non aspettano la latenza d'inferenza, che si applica alle Note On/Off.

## Note On
Una Note On con velocity pari a zero viene interpretata come Note Off e segue il relativo percorso di rilascio; non crea una nuova assegnazione né invia una Note On in uscita.

Alla Note On il codice:
1. aggiunge la nota a `noteOn`;
2. memorizza `channelNote[inputChannel] = note`;
3. rimuove la nota da `noteOff`;
4. evolve l'attività della tastiera;
5. determina la mano e invia la nota sul canale configurato per quella mano, oppure su entrambi in modalità Mix.

Non esiste una mappa dell'identità delle note o dei conteggi delle duplicazioni.

## Note Off
Il codice invia una Note Off se `left.contains(note)` o `right.contains(note)`. Rimuove i valori corrispondenti dai vettori, aggiunge la nota a `noteOff` e la rimuove da `noteOn`.

Il routing tenta di preservare la mano originale, ma non conserva il canale o la transposizione per singolo evento. Entrambi possono cambiare prima della Note Off.

## Bug e rischi critici

**BUG-002: Note duplicate**
`left` e `right` memorizzano soltanto il numero della nota. Due Note On sovrapposte della stessa nota collassano semanticamente; la prima Note Off rimuove il valore per tutte le occorrenze duplicate. Le ritrasmissioni possono essere perse o interrotte anticipatamente.

**BUG-003: Routing della Off modificabile**
Canale e transposizione della Off sono ricalcolati dai parametri correnti, non memorizzati nell'evento On corrispondente. Cambiare canale o transposizione può quindi far usare alla Note Off un routing diverso dalla Note On.

**Note trasposte fuori intervallo**
Lo spostamento d'ottava può produrre una nota fuori da 0-127. In questo caso il messaggio Note On/Off non viene inviato.

**BUG-005: Poly Aftertouch senza transposizione**
Poly Aftertouch viene instradato in base alla mano, ma usa il numero della nota originale senza applicare la transposizione configurata.

**BUG-007: Gestione della Off in modalità Mix**
In Mix una Note On viene inviata a entrambe le mani e la nota viene memorizzata in entrambi i vettori. Una Note Off successiva invia Off ad entrambe e rimuove entrambi i valori.

## Control Change
Control Change viene inviato a entrambi i canali MIDI configurati. Un unico flag globale `fromUI` intercetta gli eventi All Notes Off provenienti dai gestori UI di canale/trasposizione e inoltra l'evento con il canale di ingresso, anziché usare il normale fan-out.

## Modulation Wheel (CC 1)
La Modulation Wheel viene inoltrata con il valore ricevuto, senza trasformazioni, a entrambi i canali d'uscita configurati. Il routing è identico in Dynamic, Smooth Dynamic e Neural; non modifica il punto di divisione e non viene ritardata dalla latenza Neural.

## Poly Aftertouch
Il fan-out segue l'appartenenza alle mani attive. Se la nota è presente in entrambe, viene inviata a entrambi i canali MIDI. Per una nota già trasposta nel routing, l'evento di pressione non viene trasposto.

## Pitch Bend (Pitch Wheel)
Il Pitch Bend viene inviato al canale d'uscita dell'ultima Note On effettivamente inoltrata. Se quella nota è stata inviata a entrambe le mani in modalità Mix, il bend viene inviato a entrambi i canali. Prima della prima Note On valida, viene inviato ai canali configurati; la destinazione dell'ultima nota resta selezionata anche dopo il relativo Note Off e rimane quella realmente usata dalla nota fino alla successiva Note On valida. Quando il Pitch Bend torna al centro, il valore neutro viene inviato a entrambi i canali configurati e anche al canale dell'ultima nota, se diverso, così da azzerare eventuali bend rimasti attivi. Questo comportamento vale per tutti gli algoritmi e non è ritardato dalla latenza Neural.

## Channel Aftertouch
Viene inviato a entrambi i canali MIDI configurati e non è specifico per il canale di ingresso.

## Program Change
Viene inviato a entrambi i canali MIDI configurati.

## Altri messaggi
I messaggi MIDI System Common/System Real-Time, dati MPE oltre i casi supportati, SysEx e MTC seguono il ramo predefinito e non vengono inoltrati.

Il plug-in dichiara `PLUG_DOES_MPE 0` in `config.h` e non interpreta l'espressione MPE per singola nota. Un dispositivo MPE può inviare note come MIDI classico, ma ogni Pitch Wheel segue la destinazione dell'ultima Note On inoltrata; l'espressione per-nota non viene preservata.

## Uscita Web Audio
La build WAM accoda i messaggi MIDI in uscita e li inoltra alla porta Web MIDI selezionata dal thread idle. Se la coda si satura, dopo averla svuotata invia Sustain Off e All Notes Off su tutti i canali e azzera lo stato delle note, per evitare note incantate.
