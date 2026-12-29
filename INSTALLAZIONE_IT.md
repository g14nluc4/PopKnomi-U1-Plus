# PopKnomi U1 Plus V1.0 (release pubblica) — installazione e ripristino

> Anteprima del sorgente: il rilascio del BIN è in preparazione. Le istruzioni qui sotto fanno riferimento al futuro pacchetto completo; non eseguire il flash a partire da questa anteprima.


**Firmware sperimentale indipendente, non ufficiale.** Non è un firmware della stampante. La V1.0 pubblica è ricompilata dalla V1.1 di sviluppo già confermata sul PopKnomi dello sviluppatore; cambia soltanto la numerazione mostrata. Il proprietario del progetto ha confermato il funzionamento del BIN V1.0 dopo aggiornamento OTA sul proprio dispositivo il 29 dicembre 2026; non è garantita la compatibilità con tutte le revisioni. L'installazione da zero richiede USB e scrittura della tabella partizioni: non è stata collaudata su un secondo esemplare. Non usare un pacchetto di aggiornamento BIQU per sostituirlo. Se qualcosa non corrisponde ai controlli qui sotto, fermarsi.

## A. Se hai già PopKnomi U1 Plus di sviluppo confermata (V1.0 o V1.1)

1. Stampante ferma, alimentazione stabile. Apri la pagina web del PopKnomi.
2. In Aggiornamento firmware seleziona `firmware/PopKnomi_U1_Plus_V1_0_PUBLIC.bin`. Copia il relativo hash dal file `firmware/SHA256.txt`.
3. Verifica e carica, quindi Attiva aggiornamento verificato. Non togliere alimentazione fino al riavvio.
4. Verifica V1.0 — prima release pubblica e i dati in tempo reale; conferma la versione soltanto a test conclusi. Non caricare il BIN delle partizioni via OTA.

## B. Prima installazione dal firmware originale BIQU — Windows PowerShell, utenti esperti

Compatibilità verificata sul singolo PopKnomi con ESP32-D0WD-V3 rev. 3.1, flash 16 MiB, display circolare 240x240 GC9A01A; firmware stock identificato `pop_knomi V1.0.5-31-g367d9d5` (app0). Nessun supporto garantito per Panda Knomi o altri modelli. Il procedimento non installa nulla sulla U1.

### 1. Backup privato, prima di ogni scrittura

Usare un cavo USB dati; scollegare il PopKnomi dalla stampante se necessario per evitare alimentazioni multiple. Aprire PowerShell nella cartella estratta. Installare esptool (`python -m pip install esptool==5.7.0`). Individuare la COM dal proprio PC (COM3 è qui soltanto un esempio), entrare in modalità download BOOT tenendo premuto BOOT durante il reset/collegamento. Non confonderlo con il factory reset.

```powershell
$port = 'COM3' # sostituire con la porta effettiva
python -m esptool --chip esp32 --port $port --before no-reset --after no-reset-stub flash-id
python -m espefuse --chip esp32 --port $port summary FLASH_CRYPT_CNT ABS_DONE_0 ABS_DONE_1
```

Controllare chip, flash da 16 MB, flash encryption disabilitata (FLASH_CRYPT_CNT con parità pari; l'esemplare verificato valeva zero) e secure boot disabilitato (entrambi False). Se diverso, STOP. Non bruciare eFuse e non usare --force. Se un comando lascia il chip fuori dalla modalità di download, rientrare manualmente in BOOT prima del successivo.

```powershell
python -m esptool --chip esp32 --port $port --before no-reset --after no-reset-stub --baud 460800 read-flash 0x0 0x1000000 PopKnomi_Original_Full_Backup.bin
python -m esptool --chip esp32 --port $port --before no-reset --after no-reset-stub --baud 460800 read-flash 0x0 0x1000000 PopKnomi_Original_Verification.bin
Get-FileHash .\PopKnomi_Original_Full_Backup.bin -Algorithm SHA256
Get-FileHash .\PopKnomi_Original_Verification.bin -Algorithm SHA256
```

I due backup devono essere identici; ciascuno 16.777.216 byte. Non pubblicarli: possono contenere credenziali e dati del dispositivo. Tenere due copie al sicuro. Se la connessione è instabile provare baud 115200. Ogni mismatch richiede di fermarsi.

### 2. Controllo offline della compatibilità

```powershell
python .\tools\prepare_stock_install.py .\PopKnomi_Original_Full_Backup.bin .\PopKnomi_Original_Verification.bin
```

Lo script **non comunica con l'hardware**. Controlla che backup, partizioni, versione dell'app0, spazio app1 vuoto e stato OTA corrispondano al caso conosciuto. Se mostra STOP, non aggirare il controllo. Genera localmente la copia di OTA/partizioni originali e il selettore di avvio app1 con stato NEW e CRC. Questi file restano privati, insieme al backup. Il controllo è conservativo, nuovo e testato su un'immagine sintetica, non sul backup integrale dello sviluppatore. Non è un programma di flash automatico.

### 3. Scrittura manuale — SOLO dopo verifica di tutti i prerequisiti

Verifica i due hash dei BIN pubblicati in `firmware/SHA256.txt` con `Get-FileHash`. Mantieni l'alimentazione stabile. Non proseguire se qualunque comando fallisce; mantieni la modalità BOOT per il ripristino. La procedura conserva app0, bootloader, NVS e risorse originali. Modifica soltanto app1, la tabella partizioni e il selettore OTA.

```powershell
python -m esptool --chip esp32 --port $port --before no-reset --after no-reset-stub --baud 115200 write-flash 0x490000 .\firmware\PopKnomi_U1_Plus_V1_0_PUBLIC.bin
python -m esptool --chip esp32 --port $port --before no-reset --after no-reset-stub write-flash 0x8000 .\firmware\PopKnomi_U1_Plus_V1_0_PUBLIC_Partitions.bin
python -m esptool --chip esp32 --port $port --before no-reset write-flash 0xF000 .\local_private\Boot_App1_NEW.bin
```

Controlla «Hash of data verified» dopo ciascuna scrittura. Al termine lascia BOOT rilasciato e riavvia normalmente. Il bootloader stock rimane quello dell'unità; eventuale rollback automatico dipende dalle sue opzioni. Non considerarlo garantito. Se non parte, passa al ripristino C.

**Non usare `erase-flash`, non caricare un bootloader di altro dispositivo, non usare `platformio run -t upload`, non scrivere l'app0.**

### 4. Configurazione Wi-Fi

- Dopo il breve test dei colori, cerca la rete `PopKnomi-XXXXXX` (ultimi tre byte del proprio MAC, senza separatori).
- Password iniziale `Knomi-XXXXXX` (sostituisci X con il suffisso effettivo); username web `admin`. Apri `http://192.168.4.1/`.
- Inserisci SSID e password Wi-Fi 2,4 GHz, IP della tua Snapmaker U1, porta Moonraker (solitamente 7125), API key solo se necessaria. Non copiare IP o password di altre persone.
- **Imposta subito una password amministratore personale robusta (minimo 12 caratteri).** Dopo il cambio riconnetti l'AP e accedi con la nuova password. La password iniziale deriva dall'SSID, non è segreta; HTTP Basic non cifra il traffico. Usa esclusivamente una LAN fidata; niente accesso da Internet/port forwarding. Una password personale è richiesta per OTA.
- Dopo la connessione, pagina web via IP LAN indicato oppure `http://popknomi.local/` se mDNS funziona. Controlla HTTP 200, temperature e stato. Tema `U1 Plus`; `Arancione vivo` è il colore dimostrato.

### 5. Collaudo

Prova anteprime, orientamento, luminosità, poi una stampa. Verifica percentuale, anello, layer se disponibili, tempo residuo stimato. Conferma la versione solo a esito positivo. La U1 deve offrire Moonraker accessibile sulla LAN; il progetto è stato sviluppato con firmware esteso paxx12, non garantisce tutte le versioni o il firmware stock della stampante.

## C. Ripristino del firmware originale

Se necessario rientra in BOOT. Usa **solo il tuo backup integrale originale** verificato e lo stesso dispositivo. Controlla prima il suo hash/16 MiB. Questo ripristina dati, partizioni, bootloader e app originali; elimina le modifiche successive. Non ripristina eFuse (che non devono mai essere modificate).

```powershell
python -m esptool --chip esp32 --port $port --before no-reset --baud 115200 write-flash 0x0 .\PopKnomi_Original_Full_Backup.bin
```

Verifica il messaggio di hash riuscito e riavvia senza tenere BOOT. Se un ripristino è interrotto, non avviare l'app; rientra in BOOT e ripeti soltanto dopo aver risolto l'errore.

## D. Sorgente e verifica

`source/` contiene il progetto PlatformIO e le istruzioni per ottenere le librerie usate; vedi BUILD.md. Per compilare senza installare:

```powershell
python -m pip install platformio
cd source
python -m platformio run
```

Non usare il target upload. Verifica `BUILD.txt` per i test e `LEGGIMI.txt` per i dettagli della V1.0 pubblica. I file multimediali sono render dimostrativi, non foto del dispositivo: valori campione e colori personalizzabili. Non viene distribuito alcun firmware/asset originale BIQU.

Riferimenti: [esptool, reset modes](https://docs.espressif.com/projects/esptool/en/latest/esp32/esptool/advanced-options.html), [ESP-IDF OTA boot selection](https://github.com/espressif/esp-idf/blob/master/components/bootloader_support/src/bootloader_utility.c), [Snapmaker U1 action codes](https://github.com/Snapmaker/u1-klipper/blob/main/klippy/extras/machine_state_manager.py).
