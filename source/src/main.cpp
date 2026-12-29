#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_GC9A01A.h>
#include <Fonts/FreeSansBold9pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSans9pt7b.h>
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <AnimatedGIF.h>
#include <new>
#include <ESPmDNS.h>
#include <esp_wifi.h>
#include <esp_ota_ops.h>
#include <nvs_flash.h>
#include <nvs.h>
#include <mbedtls/sha256.h>
#include <math.h>

// Keep the factory NVS and FAT untouched, including Wi-Fi persistence.
extern "C" esp_err_t __wrap_nvs_flash_init(void){return ESP_OK;}
extern "C" esp_err_t __real_esp_wifi_init(const wifi_init_config_t*);
extern "C" esp_err_t __wrap_esp_wifi_init(const wifi_init_config_t* cfg){
  if(!cfg)return ESP_ERR_INVALID_ARG; wifi_init_config_t copy=*cfg;copy.nvs_enable=0;return __real_esp_wifi_init(&copy);
}
constexpr int MOSI_PIN=23,SCLK_PIN=18,CS_PIN=5,DC_PIN=19,RST_PIN=4,BL_PIN=2;
constexpr uint32_t LCD_HZ=40000000;
Adafruit_GC9A01A lcd(&SPI,DC_PIN,CS_PIN,RST_PIN);
WebServer server(80);
static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static const char* const heaterNames[]={"extruder","extruder1","extruder2","extruder3","heater_bed"};
struct Config {char ssid[33],pass[65],host[97],api[129],admin[65];uint16_t port;uint8_t brightness,rotation;uint32_t generation,color;};
static Config config={{0},{0},{0},{0},{0},7125,100,0,0,0xff6d22};
static constexpr uint32_t CFG_MAGIC=0x504b0401;
struct Stored{uint32_t magic;Config cfg;};
static bool storageReady=false;
// Separate NVS key, preserving V0.4 configuration blob and rollback compatibility.
struct ViewConfig {uint32_t magic;uint8_t mask,interval;uint16_t reserved;};
static constexpr uint32_t VIEW_MAGIC=0x504b0501;
static ViewConfig view{VIEW_MAGIC,7,10,0};
// Separate preference key, so V0.4/V0.5 rollback can still read their original settings.
struct ThemeConfig{uint32_t magic;uint8_t theme,speed,standby,screenSaver;uint8_t mapping[16];};
static constexpr uint32_t THEME_MAGIC=0x504b0601;
// Defaults identified from the owner's GIFs; no BIQU graphics embedded.
static constexpr uint8_t stockMapping[16]={0,0,12,0,0,0,11,9,0,6,2,0,0,1,7,12};
static ThemeConfig theme{THEME_MAGIC,0,100,0,1,{0,0,12,0,0,0,11,9,0,6,2,0,0,1,7,12}};
static const char* gifName(int n){static const char* names[]={"U1 Plus","Riscaldamento piatto","Livellamento piatto","Calibrazione flusso","Retrazione filamento","Spurgo filamento","Homing","Riscaldamento ugello","Rilevamento piatto","Errore stampa (probabile)","Stampa con lente","Stampa completata","Standby","Stampa (da verificare)"};return n>=0&&n<=13?names[n]:"?";}
static bool validTheme(const ThemeConfig& t){if(t.magic!=THEME_MAGIC||t.theme>1||t.screenSaver>1||(t.speed!=50&&t.speed!=75&&t.speed!=100&&t.speed!=125&&t.speed!=150&&t.speed!=200)||(t.standby!=0&&t.standby!=15&&t.standby!=30&&t.standby!=45&&t.standby!=60))return false;for(int i=0;i<16;i++)if(t.mapping[i]>13)return false;return true;}
static bool storeTheme(const ThemeConfig& t){if(!storageReady||!validTheme(t))return false;nvs_handle_t n;if(nvs_open_from_partition("pkcfg","settings",NVS_READWRITE,&n)!=ESP_OK)return false;esp_err_t e=nvs_set_blob(n,"theme8",&t,sizeof(t));if(e==ESP_OK)e=nvs_commit(n);nvs_close(n);return e==ESP_OK;}
static bool screenSleeping=false;static uint32_t idleSince=0,lastWake=0;static int gifPreview=0;static uint32_t gifPreviewUntil=0;static int activeGif=0,gifProblem=0;
static bool validView(const ViewConfig& v){return v.magic==VIEW_MAGIC&&v.mask>=1&&v.mask<=7&&(v.interval==5||v.interval==10||v.interval==15||v.interval==30);}
static bool storeView(const ViewConfig& v){if(!storageReady||!validView(v))return false;nvs_handle_t n;if(nvs_open_from_partition("pkcfg","settings",NVS_READWRITE,&n)!=ESP_OK)return false;esp_err_t e=nvs_set_blob(n,"display",&v,sizeof(v));if(e==ESP_OK)e=nvs_commit(n);nvs_close(n);return e==ESP_OK;}
static bool validCfg(const Config& c){return c.ssid[32]==0&&c.pass[64]==0&&c.host[96]==0&&c.api[128]==0&&c.admin[64]==0&&c.port>0&&c.brightness>=10&&c.brightness<=100&&c.rotation<4&&c.color<=0xffffff;}
static bool hasLayout(){const esp_partition_t*a=esp_partition_find_first(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_APP_OTA_1,"app1"),*b=esp_partition_find_first(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_APP_OTA_2,"app2"),*d=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_DATA_NVS,"pkcfg"),*o=esp_partition_find_first(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_APP_OTA_0,"app0");return a&&b&&d&&o&&a->address==0x490000&&a->size==0x200000&&b->address==0x690000&&b->size==0x200000&&d->address==0x890000&&d->size==0x10000&&o->address==0x10000&&o->size==0x480000;}
static void loadConfig(){if(!hasLayout())return;esp_err_t e=nvs_flash_init_partition("pkcfg");storageReady=e==ESP_OK;if(!storageReady){Serial.printf("pkcfg init: %d\n",e);return;}nvs_handle_t n;Stored b{};size_t len=sizeof(b);if(nvs_open_from_partition("pkcfg","settings",NVS_READONLY,&n)==ESP_OK){if(nvs_get_blob(n,"config",&b,&len)==ESP_OK&&len==sizeof(b)&&b.magic==CFG_MAGIC&&validCfg(b.cfg))config=b.cfg;ViewConfig v{};size_t vl=sizeof(v);if(nvs_get_blob(n,"display",&v,&vl)==ESP_OK&&vl==sizeof(v)&&validView(v))view=v;ThemeConfig t{};size_t tl=sizeof(t);bool migrate=false;if(nvs_get_blob(n,"theme8",&t,&tl)==ESP_OK&&tl==sizeof(t)&&validTheme(t))theme=t;else{tl=sizeof(t);if(nvs_get_blob(n,"theme7",&t,&tl)==ESP_OK&&tl==sizeof(t)&&validTheme(t)){theme=t;if(theme.mapping[9]==2&&theme.mapping[10]==13){theme.mapping[9]=6;theme.mapping[10]=2;}}else{tl=sizeof(t);if(nvs_get_blob(n,"theme",&t,&tl)==ESP_OK&&tl==sizeof(t)&&validTheme(t)){theme=t;bool any=false;for(uint8_t a:t.mapping)if(a)any=true;if(!any)memcpy(theme.mapping,stockMapping,sizeof(stockMapping));}}migrate=true;}nvs_close(n);if(migrate)storeTheme(theme);}}
static bool storeConfig(const Config& c){if(!storageReady)return false;nvs_handle_t n;if(nvs_open_from_partition("pkcfg","settings",NVS_READWRITE,&n)!=ESP_OK)return false;Stored b{CFG_MAGIC,c};esp_err_t e=nvs_set_blob(n,"config",&b,sizeof(b));if(e==ESP_OK)e=nvs_commit(n);nvs_close(n);return e==ESP_OK;}
// Unique identifier embedded in the binary; OTA accepts only images with this identifier plus user-provided SHA256.
static volatile const char projectMarker[] __attribute__((used))="PKU1PLUS-APP-LAYOUT-4-7D5A9721";
enum Mode:uint8_t{SETUP,OFFLINE,IDLE,PRINTING,PAUSED,HEATING,COMPLETE,ERROR_STATE,DEMO,HOMING,LEVELING,CLEANING,TOOLCHANGE,HEATBED,HEATNOZZLE,SCREENSAVER,FLOW,SWEEP,FILCHECK,FILCUT,FILRETRACT,FILPURGE,FILPUSH};
#include "action_phase.h"
struct Status{Mode mode;int progress;float temp[5],target[5];bool present[5];int active;int http;uint32_t updated,generation;char message[96];int currentLayer,totalLayer,remaining;int mainState,actionCode;bool idleBusy,phaseEvidence;int previousTool;bool toolEvent;};
static Status current={SETUP,-1,{0},{0},{false},-1,0,0,0,{0},-1,-1,-1};
static char apName[32],apPass[65],csrf[17];static uint32_t previewUntil=0;static Mode previewMode=DEMO;static bool updateActive=false;static bool wifiReady=false,mdnsReady=false;static bool pendingConnect=false;static uint32_t connectAt=0;
static Config getConfig(){Config c;portENTER_CRITICAL(&mux);c=config;portEXIT_CRITICAL(&mux);return c;}
static Status getStatus(){Status s;portENTER_CRITICAL(&mux);s=current;portEXIT_CRITICAL(&mux);return s;}
static void publish(const Status& s){portENTER_CRITICAL(&mux);if(s.generation==config.generation)current=s;portEXIT_CRITICAL(&mux);}
static const char* modeName(Mode s){switch(s){case SETUP:return "CONFIGURA";case OFFLINE:return "OFFLINE";case IDLE:return "ATTESA";case PRINTING:return "STAMPA";case PAUSED:return "PAUSA";case HEATING:return "CALORE";case COMPLETE:return "FINITA";case ERROR_STATE:return "ERRORE";case DEMO:return "DEMO";case HOMING:return "HOMING";case LEVELING:return "LIVELLO";case CLEANING:return "PULIZIA";case TOOLCHANGE:return "CAMBIO";case HEATBED:return "PIATTO";case HEATNOZZLE:return "UGELLO";case SCREENSAVER:return "SAVER";case FLOW:return "FLUSSO";case SWEEP:return "CALIBRAZIONE XY";case FILCHECK:return "CONTROLLO FILAMENTO";case FILCUT:return "TAGLIO FILAMENTO";case FILRETRACT:return "RETRAZIONE FILAMENTO";case FILPURGE:return "SPURGO FILAMENTO";case FILPUSH:return "CARICAMENTO FILAMENTO";}return "?";}
static const char* statusName(const Status& s){
 if(s.mode==LEVELING){switch(s.actionCode){case 2:return "RILEVAMENTO PIATTO";case 136:return "CONTROLLO PIATTO";case 258:return "PRE-SCANSIONE PIATTO";}}
 if(s.mode==FILCHECK&&s.actionCode==132)return "CONTROLLO ESTRUSORI";
 if(s.mode==FILPURGE&&s.actionCode==134)return "PRE-ESTRUSIONE";
 if(s.mode==FILRETRACT&&(s.actionCode==135||s.actionCode==640))return "SCARICAMENTO FILAMENTO";
 if(s.mode==SWEEP&&s.actionCode==384)return "CALIBRAZIONE VIBRAZIONI";
 return modeName(s.mode);
}
struct PhaseTracker {
 bool hadPair=false,previousValid=false,homing=false,leveling=false;
 float a=0,b=0;uint32_t homingStart=0,settledAt=0;bool settled=false;
 void update(int mainState,int actionCode,bool busy,bool phasePresent,bool pairValid,float pa,float pb,uint32_t now){
   if(mainState==3&&actionCode==258)leveling=true;
   else if(!(mainState==3&&actionCode==256))leveling=false;
   if(!busy){homing=false;settled=false;}
   if(phasePresent){
     const bool changed=busy&&hadPair&&((previousValid&&!pairValid)||(pairValid&&(fabsf(pa-a)>0.001f||fabsf(pb-b)>0.001f)));
     if(changed&&!homing){homing=true;homingStart=now;settled=false;}
     if(homing&&!pairValid)settled=false;
     if(homing&&pairValid&&!settled){settled=true;settledAt=now;}
     if(pairValid){a=pa;b=pb;hadPair=true;}previousValid=pairValid;
   }
   // idle_timeout can stay Printing for a whole print; never latch homing indefinitely.
   if(homing&&(now-homingStart>=90000u||(settled&&now-settledAt>=12000u))){homing=false;settled=false;}
 }
};
struct ToolTracker {
 int previous=-1,from=-1;uint32_t since=0;bool live=false;
 bool update(bool printing,int selected,uint32_t now){
   if(!printing||selected<0){previous=-1;from=-1;live=false;return false;}
   if(previous>=0&&selected!=previous){from=previous;since=now;live=true;}
   previous=selected;
   if(live&&now-since>=3500u)live=false;
   return live;
 }
};
static void moonTask(void*){
  PhaseTracker tracker;ToolTracker tools;uint32_t prevGeneration=UINT32_MAX;
  const char* query="/printer/objects/query?webhooks=state&print_stats=state,info,print_duration&virtual_sdcard=progress&display_status=progress,message&toolhead=extruder&extruder=temperature,target&extruder1=temperature,target&extruder2=temperature,target&extruder3=temperature,target&heater_bed=temperature,target&machine_state_manager=main_state,action_code&homing_precise_corexy=c_a_full_phase,c_b_full_phase&idle_timeout=state";
  for(;;){Config c=getConfig();Status s={SETUP,-1,{0},{0},{false},-1,0,0,c.generation};s.currentLayer=s.totalLayer=s.remaining=-1;s.mainState=s.actionCode=-1;s.previousTool=-1;if(c.generation!=prevGeneration){tracker=PhaseTracker{};tools=ToolTracker{};prevGeneration=c.generation;}
    if(c.ssid[0]&&c.host[0]){
      s.mode=OFFLINE;
      if(WiFi.status()==WL_CONNECTED){
        WiFiClient client;HTTPClient http;String url=String("http://")+c.host+":"+String(c.port)+query;
        if(http.begin(client,url)){
          http.setConnectTimeout(1200);http.setTimeout(1500);http.useHTTP10(true);if(c.api[0])http.addHeader("X-Api-Key",c.api);
          s.http=http.GET();
          if(s.http==200){
            DynamicJsonDocument doc(8192);DeserializationError err=deserializeJson(doc,http.getStream());
            JsonObject status=doc["result"]["status"].as<JsonObject>();
            if(!err&&!status.isNull()&&status.containsKey("print_stats")){
              const char* ps=status["print_stats"]["state"]|"unknown";const char* kl=status["webhooks"]["state"]|"ready";
              const char* active=status["toolhead"]["extruder"]|"";strlcpy(s.message,status["display_status"]["message"]|"",sizeof(s.message));
              for(int i=0;i<5;i++){JsonObject h=status[heaterNames[i]].as<JsonObject>();if(!h.isNull()&&h.containsKey("temperature")){s.present[i]=true;s.temp[i]=h["temperature"].as<float>();s.target[i]=h["target"]|0.0f;}if(i<4&&!strcmp(active,heaterNames[i]))s.active=i;}
              const int observedTool=s.active;if(s.active<0&&s.present[0])s.active=0;
              if(!strcmp(kl,"error")||!strcmp(kl,"shutdown")||!strcmp(ps,"error"))s.mode=ERROR_STATE;
              else if(!strcmp(ps,"printing"))s.mode=PRINTING;
              else if(!strcmp(ps,"paused"))s.mode=PAUSED;
              else if(!strcmp(ps,"complete"))s.mode=COMPLETE;
              else if(!strcmp(ps,"standby")||!strcmp(ps,"cancelled"))s.mode=IDLE;
              else s.mode=OFFLINE;
              JsonObject machine=status["machine_state_manager"].as<JsonObject>();
              s.mainState=machine["main_state"]|-1;s.actionCode=machine["action_code"]|-1;
              const char* idle=status["idle_timeout"]["state"]|"";
              s.idleBusy=!strcmp(idle,"Printing");
              JsonObject hp=status["homing_precise_corexy"].as<JsonObject>();
              bool phasePresent=hp.containsKey("c_a_full_phase")&&hp.containsKey("c_b_full_phase");
              bool pairValid=phasePresent&&!hp["c_a_full_phase"].isNull()&&!hp["c_b_full_phase"].isNull();
              tracker.update(s.mainState,s.actionCode,s.idleBusy,phasePresent,pairValid,hp["c_a_full_phase"]|0.f,hp["c_b_full_phase"]|0.f,millis());
              if(s.mode==PRINTING&&(status["print_stats"]["info"]["current_layer"]|0)>0)tracker.homing=false;
              s.phaseEvidence=tracker.homing||tracker.leveling;
              s.toolEvent=tools.update(!strcmp(ps,"printing")&&!strcmp(kl,"ready"),observedTool,millis());s.previousTool=s.toolEvent?tools.from:-1;
              const Mode reportedPhase=actionPhase(s.mainState,s.actionCode,s.mode==PRINTING);
              if((s.mode==IDLE||s.mode==PRINTING||s.mode==COMPLETE)&&reportedPhase!=IDLE){s.mode=reportedPhase;s.phaseEvidence=true;}
              else if((s.mode==IDLE||s.mode==PRINTING||s.mode==COMPLETE)&&tracker.leveling)s.mode=LEVELING;
              else if((s.mode==IDLE||s.mode==PRINTING||s.mode==COMPLETE)&&tracker.homing)s.mode=HOMING;
              else if(s.mode==PRINTING&&s.toolEvent)s.mode=TOOLCHANGE;
              else if(s.mode==IDLE||s.mode==PRINTING||s.mode==COMPLETE){
                // Explicit phase messages only; do not infer leveling from ordinary motion.
                String msg=status["display_status"]["message"]|"";msg.toLowerCase();
                bool atStart=s.mode==IDLE||s.mode==COMPLETE;JsonVariant pv=status["virtual_sdcard"]["progress"];if(!pv.isNull()&&pv.as<float>()<0.03f)atStart=true;
                if(msg.indexOf("bed leveling")>=0||msg.indexOf("bed mesh")>=0||msg.indexOf("livellamento")>=0){if(atStart)s.mode=LEVELING;}
                else if(msg.indexOf("homing")>=0||msg.indexOf("auto home")>=0){if(atStart)s.mode=HOMING;}
                else if(msg.indexOf("nozzle clean")>=0||msg.indexOf("cleaning nozzle")>=0||msg.indexOf("pulizia ugello")>=0){if(atStart)s.mode=CLEANING;}
                else if(msg.indexOf("tool change")>=0||msg.indexOf("changing tool")>=0||msg.indexOf("cambio utensile")>=0){if(atStart)s.mode=TOOLCHANGE;}
                else if(atStart){if(s.present[4]&&s.target[4]>0&&s.target[4]-s.temp[4]>3)s.mode=HEATBED;else{int warm=-1;if(s.active>=0&&s.present[s.active]&&s.target[s.active]>0&&s.target[s.active]-s.temp[s.active]>3)warm=s.active;else for(int i=0;i<4;i++){if(s.present[i]&&s.target[i]>0&&s.target[i]-s.temp[i]>3){warm=i;break;}}if(warm>=0){s.active=warm;s.mode=HEATNOZZLE;}}}
              }
              if(!strcmp(ps,"printing")||!strcmp(ps,"paused")||s.mode==COMPLETE){
                float v=preferredProgress(status["virtual_sdcard"]["progress"]|NAN,status["display_status"]["progress"]|NAN);
                if(isfinite(v))s.progress=constrain((int)lroundf(v*100.0f),0,100);
                if(s.mode==COMPLETE)s.progress=100;
                JsonObject info=status["print_stats"]["info"].as<JsonObject>();
                int total=info["total_layer"]|-1,layer=info["current_layer"]|-1;
                // Only expose explicitly supplied layer metadata; no guessing from Z or percentage.
                if(total>0&&layer>=0&&layer<=total){s.totalLayer=total;s.currentLayer=layer;}
                float elapsed=status["print_stats"]["print_duration"]|0.0f;
                if(s.mode==COMPLETE){s.remaining=0;}
                else if(isfinite(v)&&v>=0.01f&&v<=1.0f&&isfinite(elapsed)&&elapsed>=10){float eta=elapsed*(1.0f/v-1.0f);if(isfinite(eta)&&eta>=0&&eta<=3599999)s.remaining=(int)lroundf(eta);}

              }
              s.updated=millis();
            }
          }
          http.end();
        }
      }
    }
    if(s.http!=200||s.updated==0){tracker=PhaseTracker{};tools=ToolTracker{};}publish(s);vTaskDelay(pdMS_TO_TICKS(s.http==200?500:2000));
  }
}

static bool auth(){if(server.authenticate("admin",apPass))return true;server.requestAuthentication(BASIC_AUTH,"PopKnomi");return false;}
static bool authorizedPost(){if(!auth())return false;if(server.arg("token")!=csrf){server.send(403,"text/plain","Richiesta non valida");return false;}return true;}
static String htmlEscape(const char* x){String s;for(;*x;x++){switch(*x){case '&':s+="&amp;";break;case '<':s+="&lt;";break;case '>':s+="&gt;";break;case '\"':s+="&quot;";break;case '\'':s+="&#39;";break;default:s+=*x;}}return s;}
static bool validHost(const String& s){if(s.length()<1||s.length()>96)return false;for(unsigned i=0;i<s.length();i++){char c=s[i];if(!isalnum((unsigned char)c)&&c!='.'&&c!='-')return false;}return true;}
static void page(){if(!auth())return;Config c=getConfig();String h;h.reserve(16000);
 h=R"HTML(<!doctype html><html lang="it"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>PopKnomi U1 Plus</title><style>
 :root{color-scheme:dark;--ink:#f7f3ef;--muted:#a9a4a0;--accent:#ff9e52;--surface:#222225;--border:#38383d}*{box-sizing:border-box}body{margin:0;background:#141416;color:var(--ink);font:16px system-ui}main{max-width:760px;margin:auto;padding:28px 18px 48px}header{display:flex;align-items:center;gap:12px;margin-bottom:24px}.orb{width:44px;height:44px;border-radius:50%;background:#ff9351;display:grid;place-items:center;color:#241a16;font-size:30px;font-weight:bold}h1{font-size:23px;margin:0}small,.hint{color:var(--muted);font-size:13px}section{border:1px solid var(--border);border-radius:16px;background:var(--surface);padding:18px;margin:16px 0}h2{font-size:17px;margin:0 0 15px}.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(120px,1fr));gap:10px}.stat{padding:10px;border:1px solid var(--border);border-radius:9px}.stat b{display:block;font-size:22px;margin-top:3px}label{display:block;font-size:14px;color:#ddd;margin:12px 0 5px}input{width:100%;padding:11px 12px;border:1px solid #47474e;border-radius:8px;color:#fff;background:#151518;font:inherit}input[type=range]{padding:0;accent-color:var(--accent)}button{border:0;border-radius:9px;background:var(--accent);color:#241a16;font:600 15px system-ui;padding:12px 18px;margin-top:17px;cursor:pointer}button.secondary{color:var(--ink);background:#333338}a{color:var(--accent)}.warn{color:#ffd39e;font-size:13px;line-height:1.5}#message{font-size:14px;color:var(--muted)}progress{width:100%;height:13px;accent-color:var(--accent)}
 </style></head><body><main><header><div class="orb">•</div><div><h1>PopKnomi U1 Plus</h1><small>V1.0 — prima release pubblica</small></div></header><section><h2>Stato stampante</h2><div class="grid"><div class="stat"><small>Stato</small><b id="state">—</b></div><div class="stat"><small>Avanzamento</small><b id="progress">—</b></div><div class="stat"><small>Wi-Fi</small><b id="wifi">—</b></div><div class="stat"><small>Layer</small><b id="layers">—</b></div><div class="stat"><small>Residuo stimato</small><b id="eta">—</b></div></div><progress id="bar" value="0" max="100"></progress><p id="message">Connessione in corso...</p><div class="grid" id="temps"></div></section><section><h2>Connessione</h2><form method="post" action="/save"><input type="hidden" name="token" value=")HTML";
 h+=csrf;h+=R"HTML("><label for="ssid">Rete Wi-Fi (2,4 GHz)</label><input id="ssid" name="ssid" maxlength="32" value=")HTML";h+=htmlEscape(c.ssid);h+=R"HTML("><label for="pass">Password Wi-Fi</label><input id="pass" type="password" name="pass" maxlength="64" autocomplete="new-password" placeholder="Vuoto: conserva la password per la stessa rete"><label for="host">IP o nome della Snapmaker U1</label><input id="host" name="host" maxlength="96" placeholder="192.168.1.100" value=")HTML";h+=htmlEscape(c.host);h+=R"HTML("><label for="port">Porta Moonraker</label><input id="port" name="port" type="number" min="1" max="65535" required value=")HTML";h+=String(c.port);h+=R"HTML("><label for="api">API key Moonraker (facoltativa)</label><input id="api" name="api" type="password" maxlength="128" autocomplete="new-password" placeholder="Solo se Moonraker richiede autenticazione"><label for="bright">Luminosità</label><input id="bright" name="brightness" type="range" min="10" max="100" value=")HTML";h+=String(c.brightness);h+=R"HTML("><label for="color">Colore personaggio</label><input id="color" type="color" name="color" value=")HTML";char col[8];snprintf(col,sizeof(col),"#%06lx",(unsigned long)c.color);h+=col;h+=R"HTML("><div style="display:flex;gap:8px;flex-wrap:wrap;margin-top:8px"><button type="button" class="secondary" style="background:#ff6d22;min-width:40px" aria-label="Arancione vivo" title="Arancione vivo" onclick="document.getElementById('color').value='#ff6d22'">&nbsp;</button><button type="button" class="secondary" style="background:#ff8840;min-width:40px" aria-label="Arancione" onclick="document.getElementById('color').value='#ff8840'">&nbsp;</button><button type="button" class="secondary" style="background:#54b4ef;min-width:40px" aria-label="Azzurro" onclick="document.getElementById('color').value='#54b4ef'">&nbsp;</button><button type="button" class="secondary" style="background:#72d480;min-width:40px" aria-label="Verde" onclick="document.getElementById('color').value='#72d480'">&nbsp;</button><button type="button" class="secondary" style="background:#a78bfa;min-width:40px" aria-label="Viola" onclick="document.getElementById('color').value='#a78bfa'">&nbsp;</button><button type="button" class="secondary" style="background:#ef6795;min-width:40px" aria-label="Rosa" onclick="document.getElementById('color').value='#ef6795'">&nbsp;</button></div><label for="rotation">Rotazione display</label><select id="rotation" name="rotation" style="width:100%;padding:11px;background:#151518;color:#fff;border:1px solid #47474e;border-radius:8px">)HTML";for(int i=0;i<4;i++){h+="<option value='"+String(i)+"'"+(c.rotation==i?" selected":"")+">"+String(i*90)+"°</option>";}h+=R"HTML(</select><label for="admin">Nuova password amministratore / AP</label><input id="admin" type="password" name="admin" minlength="12" maxlength="63" autocomplete="new-password" placeholder="Facoltativa; obbligatoria per gli aggiornamenti Wi-Fi"><p class="warn">Impostazioni salvate nella partizione dedicata pkcfg. L'API usa solo richieste di lettura.</p><button>Salva e applica</button></form></section><section><h2>Informazioni sul display</h2><form method="post" action="/view"><input type="hidden" name="token" value=")HTML";h+=csrf;h+=R"HTML("><label style="display:flex;align-items:center;gap:8px"><input type="checkbox" name="pct" value="1" style="width:auto" )HTML";if(view.mask&1)h+="checked";h+=R"HTML(> Percentuale stampa</label><label style="display:flex;align-items:center;gap:8px"><input type="checkbox" name="layers" value="1" style="width:auto" )HTML";if(view.mask&2)h+="checked";h+=R"HTML(> Layer attuale / totale</label><label style="display:flex;align-items:center;gap:8px"><input type="checkbox" name="eta" value="1" style="width:auto" )HTML";if(view.mask&4)h+="checked";h+=R"HTML(> Tempo residuo stimato</label><label for="interval">Alterna ogni</label><select id="interval" name="interval" style="width:100%;padding:11px;color:#fff;background:#151518;border:1px solid #47474e;border-radius:8px">)HTML";for(int n:{5,10,15,30}){h+="<option value='"+String(n)+"'"+(view.interval==n?" selected":"")+">"+String(n)+" secondi</option>";}h+=R"HTML(</select><p class="hint">Le informazioni non disponibili sono saltate. Seleziona una sola informazione per mantenerla fissa. Il tempo è una stima basata sul progresso e sul tempo trascorso.</p><button>Salva preferenze display</button></form></section><section><h2>Temi e animazioni</h2><form method="post" action="/theme"><input type="hidden" name="token" value=")HTML";h+=csrf;h+=R"HTML("><label>Tema</label><select name="theme" style="width:100%;padding:10px;color:#fff;background:#151518;border:1px solid #47474e;border-radius:8px">)HTML";for(int n=0;n<2;n++){h+="<option value='"+String(n)+"'"+(theme.theme==n?" selected":"")+">"+(n?"GIF BIQU selezionate":"Personaggio U1 Plus")+"</option>";}h+=R"HTML(</select><label>Velocità animazioni</label><select name="speed" style="width:100%;padding:10px;color:#fff;background:#151518;border:1px solid #47474e;border-radius:8px">)HTML";for(int n:{50,75,100,125,150,200})h+="<option value='"+String(n)+"'"+(theme.speed==n?" selected":"")+">"+String(n)+"%</option>";h+=R"HTML(</select><label>Spegnimento display in attesa</label><select name="standby" style="width:100%;padding:10px;color:#fff;background:#151518;border:1px solid #47474e;border-radius:8px">)HTML";for(int n:{0,15,30,45,60})h+="<option value='"+String(n)+"'"+(theme.standby==n?" selected":"")+">"+(n?String(n)+" minuti":"Mai")+"</option>";h+=R"HTML(</select><label style="display:flex;align-items:center;gap:8px"><input type="checkbox" name="saver" value="1" style="width:auto" )HTML";if(theme.screenSaver)h+="checked";h+=R"HTML(> Screensaver animato dopo 30 secondi in attesa</label><p class="hint">Lo schermo si riaccende da solo appena cambia lo stato della stampante. Le GIF originali non cambiano colore; la stampa può mantenere le informazioni live.</p><button>Salva tema</button></form><form method="post" action="/wake"><input type="hidden" name="token" value=")HTML";h+=csrf;h+=R"HTML("><button class="secondary">Risveglia display</button></form><p id="machineinfo" class="hint"></p><p id="gifstatus" class="hint">GIF originale: —</p></section><section><h2>GIF originali BIQU</h2><p class="hint">Lettura diretta dalla partizione originale, in sola lettura. I numeri 1–13 corrispondono alle GIF individuate nel backup. Usa l’anteprima per identificarle, poi assegna una GIF allo stato desiderato. Da lasciare a zero per mantenere la grafica U1 Plus.</p><form method="post" action="/gifpreview"><input type="hidden" name="token" value=")HTML";h+=csrf;h+=R"HTML("><label>Animazione da provare</label><select name="gif" style="width:100%;padding:10px;color:#fff;background:#151518;border:1px solid #47474e;border-radius:8px">)HTML";for(int n=1;n<=13;n++)h+="<option value='"+String(n)+"'>"+String(n)+" - "+String(gifName(n))+"</option>";h+=R"HTML(</select><button class="secondary">Anteprima GIF 30 s</button></form><form method="post" action="/gifmap"><input type="hidden" name="token" value=")HTML";h+=csrf;h+=R"HTML("><label>Stato</label><select id="mapstate" name="state" style="width:100%;padding:10px;color:#fff;background:#151518;border:1px solid #47474e;border-radius:8px">)HTML";for(int n:{2,4,6,7,9,10,11,12,13,14,15}){h+="<option value='"+String(n)+"'>"+String(modeName((Mode)n))+" ("+(theme.mapping[n]?String(gifName(theme.mapping[n])):String("U1 Plus"))+")</option>";}h+=R"HTML(</select><label>GIF associata</label><select id="mapgif" name="gif" style="width:100%;padding:10px;color:#fff;background:#151518;border:1px solid #47474e;border-radius:8px"><option value="0">Personaggio U1 Plus</option>)HTML";for(int n=1;n<=13;n++)h+="<option value='"+String(n)+"'>"+String(n)+" - "+String(gifName(n))+"</option>";h+=R"HTML(</select><button>Salva associazione</button></form><form method="post" action="/gifdefaults"><input type="hidden" name="token" value=")HTML";h+=csrf;h+=R"HTML("><button class="secondary">Ripristina associazioni consigliate</button></form><p id="mapsaved" role="status" class="hint"></p><p class="hint">Le associazioni consigliate sono modificabili. Pulizia, cambio utensile e pausa mantengono U1 Plus se non associati manualmente. Durante STAMPA resta il personaggio con percentuale, layer e tempo residuo.</p></section><section><h2>Display</h2><p class="hint">Anteprima di un’animazione per 30 secondi. I valori mostrati sono simulati. Le fasi supportate seguono i codici U1; il taglio non ha ancora un segnale dedicato.</p><form method="post" action="/preview"><input type="hidden" name="token" value=")HTML";h+=csrf;h+=R"HTML("><label>Animazione</label><select name="mode" style="width:100%;padding:10px;background:#151518;color:#fff"><option value="8">Stampa 64%</option><option value="9">Homing</option><option value="10">Bed leveling</option><option value="11">Pulizia ugello</option><option value="12">Cambio utensile</option><option value="13">Riscaldamento piatto</option><option value="14">Riscaldamento ugello</option><option value="2">Standby</option><option value="4">Pausa</option><option value="6">Fine stampa</option><option value="7">Errore</option><option value="15">Screensaver</option><option value="16">Calibrazione flusso</option><option value="17">Calibrazione XY</option><option value="18">Controllo filamento</option><option value="19">Taglio filamento (anteprima)</option><option value="20">Retrazione / scaricamento filamento</option><option value="21">Spurgo / pre-estrusione filamento</option><option value="22">Caricamento filamento</option></select><button class="secondary">Mostra anteprima</button></form></section><section><h2>Aggiornamento firmware</h2><p class="hint">Solo firmware PopKnomi U1 Plus compatibile con il nuovo layout. Lo slot BIQU resta escluso.</p><p>)HTML";h+=storageReady?"Memoria dedicata: OK":"Memoria dedicata: non disponibile";h+=R"HTML(</p><form method="post" action="/confirm?token=)HTML";h+=csrf;h+=R"HTML("><button class="secondary">Conferma versione in uso</button></form><form method="post" enctype="multipart/form-data" action="/update?token=)HTML";h+=csrf;h+=R"HTML(" id="ota"><label>SHA256 atteso del BIN</label><input id="sha" name="sha" required pattern="[0-9a-fA-F]{64}" maxlength="64"><label>File BIN</label><input type="file" name="firmware" accept=".bin" required><button>Verifica e carica</button></form><form method="post" action="/activate?token=)HTML";h+=csrf;h+=R"HTML("><button class="secondary">Attiva aggiornamento verificato</button></form><p class="warn">Prima di aggiornare configura una password personale di almeno 12 caratteri. Non spegnere durante la scrittura.</p></section><script>
 document.getElementById('ota').addEventListener('submit',e=>{const f=e.currentTarget;f.action=f.action.split('&sha=')[0]+'&sha='+encodeURIComponent(document.getElementById('sha').value);});
 let currentMapping=null;
function updateMap(v){currentMapping=v.mapping;const st=document.getElementById('mapstate'),gf=document.getElementById('mapgif');if(!st||!gf||!currentMapping)return;for(const opt of st.options){const n=Number(opt.value);const label=opt.textContent.split(' (')[0];const g=currentMapping[n];const go=Array.from(gf.options).find(x=>Number(x.value)===g);opt.textContent=label+' ('+(go?go.textContent:'U1 Plus')+')';}}
document.getElementById('mapstate').addEventListener('change',()=>{if(currentMapping)document.getElementById('mapgif').value=String(currentMapping[Number(document.getElementById('mapstate').value)]);});
for(const f of document.querySelectorAll('form')){if(!['/gifmap','/gifdefaults','/gifpreview','/theme','/wake','/preview','/view'].includes(f.getAttribute('action')))continue;const note=document.createElement('p');note.className='hint';note.setAttribute('role','status');f.append(note);f.addEventListener('submit',async e=>{e.preventDefault();const btn=f.querySelector('button');if(btn)btn.disabled=true;note.textContent='Salvataggio…';try{const body=new URLSearchParams(new FormData(f));body.set('ajax','1');const r=await fetch(f.getAttribute('action'),{method:'POST',body,cache:'no-store'});const msg=await r.text();if(!r.ok)throw Error(msg);note.textContent=f.getAttribute('action').includes('preview')?'Anteprima avviata (30 s)':'Salvato ✓';await refresh();}catch(e){note.textContent='Errore: '+e.message;}finally{if(btn)btn.disabled=false;}});}
async function refresh(){try{const r=await fetch('/status',{cache:'no-store'});if(!r.ok)throw Error();const v=await r.json();const first=!currentMapping;updateMap(v);if(first&&currentMapping)document.getElementById('mapgif').value=String(currentMapping[Number(document.getElementById('mapstate').value)]);document.getElementById('machineinfo').textContent='U1: main_state '+v.main_state+' · action_code '+v.action_code+(v.idle_busy?' · Attività':'')+(v.phase_evidence?' · Fase rilevata':'')+(v.tool_event?' · Utensile '+v.previous_tool+' → '+v.active_tool:'');document.getElementById('state').textContent=v.state;document.getElementById('progress').textContent=v.progress<0?'—':v.progress+'%';document.getElementById('bar').value=Math.max(0,v.progress);document.getElementById('wifi').textContent=v.wifi?'Online':'Offline';document.getElementById('layers').textContent=v.current_layer>=0&&v.total_layer>0?v.current_layer+'/'+v.total_layer:'—';document.getElementById('eta').textContent=v.remaining>=0?'~ '+Math.floor(v.remaining/3600)+'h '+Math.floor((v.remaining%3600)/60)+'m':'—';document.getElementById('message').textContent=(v.wifi?'IP '+v.ip+' · ':'')+(v.http===401||v.http===403?'Moonraker richiede autorizzazione.':v.http===200?'Moonraker HTTP 200':v.http===0?'In attesa di connessione':'Moonraker HTTP '+v.http)+(v.phase_message?' · '+v.phase_message:'');document.getElementById('gifstatus').textContent=(v.sleeping?'Display in standby · ':'')+(v.gif_error?'GIF non disponibile, grafica U1 Plus (codice '+v.gif_error+')':v.gif?'Riproduzione GIF '+v.gif:'Grafica U1 Plus');const el=document.getElementById('temps');el.replaceChildren();v.heaters.forEach(x=>{const box=document.createElement('div');box.className='stat';const label=document.createElement('small');label.textContent=x.name;const val=document.createElement('b');val.textContent=Math.round(x.temp)+' °C';const sub=document.createElement('small');sub.textContent='Target '+Math.round(x.target)+' °C';box.append(label,val,sub);el.append(box)});}catch(e){document.getElementById('message').textContent='Pagina non connessa al display';}}refresh();setInterval(refresh,2000);
 </script></main></body></html>)HTML";
 server.sendHeader("Cache-Control","no-store");server.send(200,"text/html; charset=utf-8",h);
}
static void webStatus(){if(!auth())return;Status s=getStatus();StaticJsonDocument<2048> doc;doc["main_state"]=s.mainState;doc["action_code"]=s.actionCode;doc["idle_busy"]=s.idleBusy;doc["phase_evidence"]=s.phaseEvidence;doc["active_tool"]=s.active>=0?s.active+1:0;doc["tool_event"]=s.toolEvent;doc["previous_tool"]=s.previousTool>=0?s.previousTool+1:0;doc["theme"]=theme.theme;JsonArray maps=doc.createNestedArray("mapping");for(uint8_t n:theme.mapping)maps.add(n);doc["state"]=statusName(s);doc["progress"]=s.progress;doc["wifi"]=WiFi.status()==WL_CONNECTED;doc["ip"]=WiFi.localIP().toString();doc["http"]=s.http;doc["phase_message"]=s.message;doc["sleeping"]=screenSleeping;doc["gif"]=activeGif;doc["gif_error"]=gifProblem;doc["current_layer"]=s.totalLayer>0?s.currentLayer:-1;doc["total_layer"]=s.totalLayer>0?s.totalLayer:-1;doc["remaining"]=(s.mode==PRINTING||s.mode==PAUSED||s.mode==COMPLETE)?s.remaining:-1;JsonArray a=doc.createNestedArray("heaters");for(int i=0;i<5;i++){if(!s.present[i])continue;JsonObject h=a.createNestedObject();h["name"]=i==4?"Piatto":String("Ugello ")+String(i+1);h["temp"]=s.temp[i];h["target"]=s.target[i];}String j;serializeJson(doc,j);server.sendHeader("Cache-Control","no-store");server.send(200,"application/json",j);}
static void savedResponse(){if(server.hasArg("ajax"))server.send(200,"text/plain; charset=utf-8","Salvato");else{server.sendHeader("Location","/");server.send(303,"text/plain","");}}
static void redirectHome(){server.sendHeader("Location","/");server.send(303,"text/plain","");}
static void save(){if(!authorizedPost())return;Config c=getConfig(),previous=c;String ssid=server.arg("ssid"),pass=server.arg("pass"),host=server.arg("host"),api=server.arg("api");host.trim();long port=server.arg("port").toInt(),bright=server.arg("brightness").toInt();
 String color=server.arg("color"),admin=server.arg("admin");long rotation=server.arg("rotation").toInt();bool colorOK=color.length()==7&&color[0]=='#';for(unsigned i=1;i<color.length();i++)if(!isxdigit((unsigned char)color[i]))colorOK=false;
 if(ssid.length()>32||pass.length()>64||(host.length()&&!validHost(host))||api.length()>128||port<1||port>65535||bright<10||bright>100||rotation<0||rotation>3||!colorOK||(admin.length()&&(admin.length()<12||admin.length()>63))){server.send(400,"text/plain","Parametri non validi");return;}
 bool same=ssid==c.ssid;if(!same||pass.length())strlcpy(c.pass,pass.c_str(),sizeof(c.pass));if(host!=c.host||api.length())strlcpy(c.api,api.c_str(),sizeof(c.api));strlcpy(c.ssid,ssid.c_str(),sizeof(c.ssid));strlcpy(c.host,host.c_str(),sizeof(c.host));c.port=(uint16_t)port;c.brightness=(uint8_t)bright;c.rotation=(uint8_t)rotation;c.color=strtoul(color.c_str()+1,nullptr,16);if(admin.length())strlcpy(c.admin,admin.c_str(),sizeof(c.admin));c.generation++;
 if(!storeConfig(c)){server.send(500,"text/plain","Salvataggio non riuscito: controllare pkcfg. Nessuna modifica applicata.");return;}
 portENTER_CRITICAL(&mux);config=c;Status fresh={OFFLINE,-1,{0},{0},{false},-1,0,0,c.generation};current=fresh;portEXIT_CRITICAL(&mux);
 ledcWrite(0,map(c.brightness,0,100,0,255));previewUntil=0;pendingConnect=strcmp(previous.ssid,c.ssid)||strcmp(previous.pass,c.pass)||strcmp(previous.admin,c.admin);connectAt=millis()+500;redirectHome();
}
static uint32_t viewSince=0;
static void saveView(){if(!authorizedPost())return;ViewConfig v{VIEW_MAGIC,(uint8_t)((server.hasArg("pct")?1:0)|(server.hasArg("layers")?2:0)|(server.hasArg("eta")?4:0)),(uint8_t)server.arg("interval").toInt(),0};if(!validView(v)){server.send(400,"text/plain","Selezionare almeno una informazione e un intervallo valido");return;}if(!storeView(v)){server.send(500,"text/plain","Non riesco a salvare le preferenze");return;}view=v;viewSince=millis();savedResponse();}
static void saveTheme(){if(!authorizedPost())return;ThemeConfig t=theme;t.theme=server.arg("theme").toInt();t.speed=server.arg("speed").toInt();t.standby=server.arg("standby").toInt();t.screenSaver=server.hasArg("saver");if(!validTheme(t)){server.send(400,"text/plain","Parametri tema non validi");return;}if(!storeTheme(t)){server.send(500,"text/plain","Salvataggio non riuscito");return;}theme=t;lastWake=millis();savedResponse();}
static void wakeDisplay(){if(!authorizedPost())return;lastWake=millis();idleSince=lastWake;savedResponse();}
static void gifPreviewHandler(){if(!authorizedPost())return;int n=server.arg("gif").toInt();if(n<1||n>13){server.send(400,"text/plain","GIF non valida");return;}gifPreview=n;gifPreviewUntil=millis()+30000;lastWake=millis();gifProblem=0;previewUntil=0;savedResponse();}
static void defaultGifMap(){if(!authorizedPost())return;ThemeConfig t=theme;memcpy(t.mapping,stockMapping,sizeof(stockMapping));if(!storeTheme(t)){server.send(500,"text/plain","Salvataggio non riuscito");return;}theme=t;gifProblem=0;lastWake=millis();savedResponse();}
static void gifMapHandler(){if(!authorizedPost())return;int n=server.arg("state").toInt(),g=server.arg("gif").toInt();if(n<2||n>15||n==3||n==5||n==8||g<0||g>13){server.send(400,"text/plain","Associazione non valida");return;}ThemeConfig t=theme;t.mapping[n]=g;if(!storeTheme(t)){server.send(500,"text/plain","Salvataggio non riuscito");return;}theme=t;gifProblem=0;lastWake=millis();savedResponse();}
static void preview(){if(!authorizedPost())return;long m=server.arg("mode").toInt();previewMode=(m>=2&&m<=22)?(Mode)m:DEMO;previewUntil=millis()+30000;gifPreviewUntil=0;lastWake=millis();savedResponse();}

static const esp_partition_t* staged=nullptr;static const esp_partition_t* target=nullptr;static esp_ota_handle_t otaHandle=0;static bool otaOpen=false,otaGood=false;static size_t otaBytes=0;static char expectedSHA[65],otaResult[128];static mbedtls_sha256_context shaCtx;static bool shaOpen=false;
static void otaFail(const char* why){if(otaOpen){esp_ota_abort(otaHandle);otaOpen=false;}if(shaOpen){mbedtls_sha256_free(&shaCtx);shaOpen=false;}otaGood=false;staged=nullptr;updateActive=false;strlcpy(otaResult,why,sizeof(otaResult));}
static const esp_partition_t* otherSlot(){if(!hasLayout())return nullptr;const esp_partition_t* run=esp_ota_get_running_partition();if(!run)return nullptr;if(run->address==0x490000)return esp_partition_find_first(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_APP_OTA_2,"app2");if(run->address==0x690000)return esp_partition_find_first(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_APP_OTA_1,"app1");return nullptr;}
static bool markerValid(const esp_partition_t* p,size_t bytes){char needle[sizeof(projectMarker)];for(size_t i=0;i<sizeof(needle);i++)needle[i]=projectMarker[i];uint8_t buf[512];size_t match=0;for(size_t off=0;off<bytes;){size_t n=min(sizeof(buf),bytes-off);if(esp_partition_read(p,off,buf,n)!=ESP_OK)return false;for(size_t i=0;i<n;i++){if(buf[i]==(uint8_t)needle[match]){if(++match==sizeof(needle)-1)return true;}else match=buf[i]==(uint8_t)needle[0]?1:0;}off+=n;delay(0);}return false;}
static bool otaAuth(){Config c=getConfig();return strlen(c.admin)>=12&&server.authenticate("admin",apPass)&&server.arg("token")==csrf;}
static void upload(){HTTPUpload& u=server.upload();if(u.status==UPLOAD_FILE_START){staged=nullptr;otaGood=false;otaResult[0]=0;otaBytes=0;String sha=server.arg("sha");if(!otaAuth()||sha.length()!=64){otaFail("Autorizzazione o SHA256 mancante");return;}for(unsigned i=0;i<sha.length();i++)if(!isxdigit((unsigned char)sha[i])){otaFail("SHA256 non valido");return;}sha.toLowerCase();strlcpy(expectedSHA,sha.c_str(),sizeof(expectedSHA));target=otherSlot();if(!target||target->size!=0x200000){otaFail("Layout non compatibile");return;}esp_ota_img_states_t state;if(esp_ota_get_state_partition(esp_ota_get_running_partition(),&state)==ESP_OK&&state==ESP_OTA_IMG_PENDING_VERIFY){otaFail("Confermare prima la versione in uso");return;}if(esp_ota_begin(target,OTA_SIZE_UNKNOWN,&otaHandle)!=ESP_OK){otaFail("Impossibile iniziare OTA");return;}otaOpen=true;updateActive=true;mbedtls_sha256_init(&shaCtx);shaOpen=true;mbedtls_sha256_starts_ret(&shaCtx,0);}
 else if(u.status==UPLOAD_FILE_WRITE&&otaOpen){if(otaBytes+u.currentSize>target->size||(otaBytes==0&&(u.currentSize==0||u.buf[0]!=0xe9))){otaFail("Dimensione o intestazione BIN non valida");return;}if(esp_ota_write(otaHandle,u.buf,u.currentSize)!=ESP_OK){otaFail("Scrittura OTA fallita");return;}mbedtls_sha256_update_ret(&shaCtx,u.buf,u.currentSize);otaBytes+=u.currentSize;}
 else if(u.status==UPLOAD_FILE_END&&otaOpen){unsigned char digest[32];mbedtls_sha256_finish_ret(&shaCtx,digest);mbedtls_sha256_free(&shaCtx);shaOpen=false;char hex[65];for(int i=0;i<32;i++)snprintf(hex+i*2,3,"%02x",digest[i]);if(strcmp(hex,expectedSHA)||!markerValid(target,otaBytes)){otaFail("SHA256 o identificatore firmware non valido");return;}esp_err_t e=esp_ota_end(otaHandle);otaOpen=false;updateActive=false;if(e!=ESP_OK){otaFail("Immagine non valida");return;}staged=target;otaGood=true;strlcpy(otaResult,"BIN verificato: premere Attiva aggiornamento",sizeof(otaResult));}
 else if(u.status==UPLOAD_FILE_ABORTED){otaFail("Upload interrotto");}}
static void uploadDone(){if(!otaAuth()){server.send(403,"text/plain","Autorizzazione richiesta");return;}server.send(otaGood?200:400,"text/html; charset=utf-8",String("<p>")+htmlEscape(otaResult)+"</p><a href='/'>Torna alla pagina</a>");}
static void confirmVersion(){if(!authorizedPost())return;const esp_partition_t* r=esp_ota_get_running_partition();if(!r||(r->address!=0x490000&&r->address!=0x690000)||!hasLayout()){server.send(400,"text/plain","Layout non valido");return;}esp_ota_img_states_t ss;esp_err_t e=esp_ota_get_state_partition(r,&ss);if(e==ESP_OK&&(ss==ESP_OTA_IMG_PENDING_VERIFY||ss==ESP_OTA_IMG_NEW))e=esp_ota_mark_app_valid_cancel_rollback();if(e==ESP_OK||e==ESP_ERR_NOT_FOUND){server.send(200,"text/html","<p>Versione confermata.</p><a href='/'>Torna</a>");}else server.send(500,"text/plain","Conferma non riuscita");}
static void activate(){if(!authorizedPost())return;if(!otaAuth()){server.send(403,"text/plain","Configurare password amministratore personale");return;}if(!staged||!otaGood||staged!=otherSlot()){server.send(400,"text/plain","Nessun aggiornamento verificato");return;}if(esp_ota_set_boot_partition(staged)!=ESP_OK){server.send(500,"text/plain","Errore selezione slot");return;}server.send(200,"text/plain","Riavvio nella versione aggiornata");delay(1000);ESP.restart();}

static void setupWiFi(){
 uint8_t mac[6];esp_read_mac(mac,ESP_MAC_WIFI_STA);snprintf(apName,sizeof(apName),"PopKnomi-%02X%02X%02X",mac[3],mac[4],mac[5]);snprintf(apPass,sizeof(apPass),"Knomi-%02X%02X%02X",mac[3],mac[4],mac[5]);snprintf(csrf,sizeof(csrf),"%08lx%08lx",(unsigned long)esp_random(),(unsigned long)esp_random());
 Config c=getConfig();if(c.admin[0])strlcpy(apPass,c.admin,sizeof(apPass));WiFi.persistent(false);wifiReady=WiFi.mode(WIFI_AP_STA);if(wifiReady){WiFi.setAutoReconnect(true);wifiReady=WiFi.softAP(apName,apPass);}
 if(wifiReady){server.on("/",HTTP_GET,page);server.on("/status",HTTP_GET,webStatus);server.on("/save",HTTP_POST,save);server.on("/preview",HTTP_POST,preview);server.on("/view",HTTP_POST,saveView);server.on("/theme",HTTP_POST,saveTheme);server.on("/wake",HTTP_POST,wakeDisplay);server.on("/gifpreview",HTTP_POST,gifPreviewHandler);server.on("/gifmap",HTTP_POST,gifMapHandler);server.on("/gifdefaults",HTTP_POST,defaultGifMap);server.on("/update",HTTP_POST,uploadDone,upload);server.on("/confirm",HTTP_POST,confirmVersion);server.on("/activate",HTTP_POST,activate);server.onNotFound([](){server.send(404,"text/plain","Pagina non trovata");});server.begin();Serial.printf("AP: %s | IP: %s | admin: admin\n",apName,WiFi.softAPIP().toString().c_str());if(c.ssid[0])WiFi.begin(c.ssid,c.pass);}
 else Serial.println("ERRORE Wi-Fi AP non avviato");
 if(xTaskCreatePinnedToCore(moonTask,"moonraker",7168,nullptr,1,nullptr,0)!=pdPASS)Serial.println("ERRORE task Moonraker");
}

// Tile canvas of the tested V0.2 with an antialiasing blend helper.
class TileCanvas:public Adafruit_GFX{public:static constexpr int ROWS=16;uint16_t pixels[240*ROWS];int top=0;TileCanvas():Adafruit_GFX(240,240){}
 void drawPixel(int16_t x,int16_t y,uint16_t c)override{if(x>=0&&x<240&&y>=top&&y<top+ROWS)pixels[(y-top)*240+x]=c;}
 void fillRect(int16_t x,int16_t y,int16_t w,int16_t h,uint16_t c)override{if(w<=0||h<=0)return;int x0=max(0,(int)x),x1=min(240,(int)x+w),y0=max(top,(int)y),y1=min(top+ROWS,(int)y+h);for(int yy=y0;yy<y1;yy++)for(int xx=x0;xx<x1;xx++)pixels[(yy-top)*240+xx]=c;}
 void writeFillRect(int16_t x,int16_t y,int16_t w,int16_t h,uint16_t c)override{fillRect(x,y,w,h,c);}void drawFastVLine(int16_t x,int16_t y,int16_t h,uint16_t c)override{fillRect(x,y,1,h,c);}void drawFastHLine(int16_t x,int16_t y,int16_t w,uint16_t c)override{fillRect(x,y,w,1,c);}void writeFastVLine(int16_t x,int16_t y,int16_t h,uint16_t c)override{fillRect(x,y,1,h,c);}void writeFastHLine(int16_t x,int16_t y,int16_t w,uint16_t c)override{fillRect(x,y,w,1,c);}
 static uint16_t blend(uint16_t bg,uint16_t fg,float a){if(a<=0)return bg;if(a>=1)return fg;int alpha=(int)(a*256+0.5f),inv=256-alpha;return (((((bg>>11)&31)*inv+((fg>>11)&31)*alpha+128)>>8)<<11)|(((((bg>>5)&63)*inv+((fg>>5)&63)*alpha+128)>>8)<<5)|(((bg&31)*inv+(fg&31)*alpha+128)>>8);}
 void aa(int x,int y,uint16_t c,float a){if(x>=0&&x<240&&y>=top&&y<top+ROWS&&a>0){uint16_t& b=pixels[(y-top)*240+x];b=blend(b,c,a);}}
} canvas;
static uint16_t bgDither[16][256];static uint32_t renderedColor=0xffffffff;static int renderedRotation=-1;
static uint16_t rgb(uint8_t r,uint8_t g,uint8_t b){return ((r&0xf8)<<8)|((g&0xfc)<<3)|(b>>3);}
static void updatePalette(uint32_t color){if(color==renderedColor)return;renderedColor=color;int r=(color>>16)&255,g=(color>>8)&255,b=color&255;for(int i=0;i<256;i++){float f=i/255.f;auto ch=[f](int x){return (int)constrain((x+(255-x)*0.13f)*(1.f-.13f*f),0.f,255.f);};int rr=ch(r),gg=ch(g),bb=ch(b);for(int v=0;v<16;v++)bgDither[v][i]=rgb(min(255,rr+v/2),min(255,gg+v/4),min(255,bb+v/2));}}
static uint16_t smoothPixel(int x,int y,int d2){static const uint8_t threshold[4][4]={{0,8,2,10},{12,4,14,6},{3,11,1,9},{15,7,13,5}};return bgDither[threshold[y&3][x&3]][(d2*255)/14161];}
static void circleAA(float cx,float cy,float r,uint16_t col){int y0=max(canvas.top,(int)floorf(cy-r-1)),y1=min(canvas.top+15,(int)ceilf(cy+r+1));int x0=max(0,(int)floorf(cx-r-1)),x1=min(239,(int)ceilf(cx+r+1));for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){float dx=x-cx,dy=y-cy,d2=dx*dx+dy*dy;if(d2<(r-.5f)*(r-.5f))canvas.drawPixel(x,y,col);else if(d2<(r+.5f)*(r+.5f))canvas.aa(x,y,col,r+.5f-sqrtf(d2));}}
static void strokeAA(float x1,float y1,float x2,float y2,float radius,uint16_t col){int y0=max(canvas.top,(int)floorf(min(y1,y2)-radius-1)),yend=min(canvas.top+15,(int)ceilf(max(y1,y2)+radius+1));int x0=max(0,(int)floorf(min(x1,x2)-radius-1)),xend=min(239,(int)ceilf(max(x1,x2)+radius+1));float dx=x2-x1,dy=y2-y1,len=dx*dx+dy*dy;for(int y=y0;y<=yend;y++)for(int x=x0;x<=xend;x++){float k=len>0?constrain(((x-x1)*dx+(y-y1)*dy)/len,0.f,1.f):0.f;float xx=x-(x1+k*dx),yy=y-(y1+k*dy),d=xx*xx+yy*yy;if(d<(radius+.5f)*(radius+.5f))canvas.aa(x,y,col,radius+.5f-sqrtf(d));}}
static void capsule(float x,float y,float r,float h,uint16_t c){strokeAA(x,y-h,x,y+h,r,c);}
static void centered(const char* txt,int x,int y,uint8_t sz,uint16_t c){canvas.setFont(nullptr);canvas.setTextSize(sz);canvas.setTextColor(c);canvas.setTextWrap(false);int16_t x1,y1;uint16_t w,h;canvas.getTextBounds(txt,0,0,&x1,&y1,&w,&h);canvas.setCursor(x-(int)w/2,y-(int)h/2);canvas.print(txt);}
// Rounded seven-segment digits; all strokes rasterized at native resolution with coverage blending.
static void digit(int n,float x,float y,uint16_t c,float scale){static const uint8_t mask[]={0x3f,0x06,0x5b,0x4f,0x66,0x6d,0x7d,0x07,0x7f,0x6f};static const float seg[7][4]={{3,0,11,0},{14,3,14,10},{14,14,14,21},{3,24,11,24},{0,14,0,21},{0,3,0,10},{3,12,11,12}};if(n<0||n>9)return;for(int j=0;j<7;j++)if(mask[n]&(1<<j))strokeAA(x+seg[j][0]*scale,y+seg[j][1]*scale,x+seg[j][2]*scale,y+seg[j][3]*scale,1.9f,c);}
static void percentage(int p,int x,int y,uint16_t c){if(p<0){strokeAA(x-16,y-3,x-5,y-3,1.8f,c);strokeAA(x+5,y-3,x+16,y-3,1.8f,c);return;}int n=(p==100?3:(p>=10?2:1));float scale=n<3?1.18f:1.0f;float start=x-(n*18-4)*scale/2.0f;int v=p;int ds[3];for(int i=n-1;i>=0;i--){ds[i]=v%10;v/=10;}for(int i=0;i<n;i++)digit(ds[i],start+i*18*scale,y-20,c,scale);strokeAA(x-5,y+22,x+5,y+10,1.15f,c);circleAA(x-4,y+12,2.4f,c);circleAA(x+4,y+20,2.4f,c);}
// Original GIF catalogue from the owner's actual flash extraction results.
struct GifEntry{uint32_t offset,length;};static constexpr GifEntry originalGifs[]={
 {0x008000,91484},{0x01f000,86819},{0x035000,54890},{0x043000,111691},{0x05f000,29961},{0x067000,96975},{0x07f000,101677},{0x098000,148011},{0x0bd000,136918},{0x0df000,146230},{0x103000,116724},{0x120000,37170},{0x12a000,86937}};
static const esp_partition_t* originalFat=nullptr;static const GifEntry* readingGif=nullptr;static AnimatedGIF* decoder=nullptr;static bool gifOpened=false;static int gifFailedId=0;static uint32_t gifNextFrame=0;
static void* originalOpen(const char* name,int32_t* length){int n=atoi(name);if(n<1||n>13)return nullptr;originalFat=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_DATA_SPIFFS,"spiffs");if(!originalFat||originalFat->address!=0x910000||originalFat->size!=0x6e0000)return nullptr;readingGif=&originalGifs[n-1];if(readingGif->offset+readingGif->length>originalFat->size)return nullptr;uint8_t h[10],end=0;if(esp_partition_read(originalFat,readingGif->offset,h,sizeof(h))!=ESP_OK||memcmp(h,"GIF89a",6)||h[6]!=240||h[7]!=0||h[8]!=240||h[9]!=0||esp_partition_read(originalFat,readingGif->offset+readingGif->length-1,&end,1)!=ESP_OK||end!=0x3b)return nullptr;*length=readingGif->length;return (void*)readingGif;}
static void originalClose(void*){readingGif=nullptr;}
static int32_t originalRead(GIFFILE* f,uint8_t* buf,int32_t n){if(!f||!buf||!originalFat||!f->fHandle||n<0||f->iPos<0||f->iPos>f->iSize)return 0;const GifEntry* e=(const GifEntry*)f->fHandle;n=min(n,f->iSize-f->iPos);if(n==0||uint32_t(f->iPos+n)>e->length)return 0;if(esp_partition_read(originalFat,e->offset+f->iPos,buf,n)!=ESP_OK)return 0;f->iPos+=n;return n;}
static int32_t originalSeek(GIFFILE* f,int32_t pos){if(!f)return 0;f->iPos=constrain(pos,0,f->iSize);return f->iPos;}
static void originalDraw(GIFDRAW* d){int y=d->iY+d->y,x=d->iX,w=d->iWidth;if(y<0||y>=240||x<0||x>=240||w<=0)return;w=min(w,240-x);uint16_t pixels[240];const uint8_t* idx=d->pPixels;const uint16_t* pal=d->pPalette;if(!idx||!pal)return;
 if(!d->ucHasTransparency||d->ucDisposalMethod==2){for(int i=0;i<w;i++){uint8_t k=idx[i];if(d->ucHasTransparency&&k==d->ucTransparent)k=d->ucBackground;pixels[i]=pal[k];}lcd.drawRGBBitmap(x,y,pixels,w,1);}
 else {for(int i=0;i<w;){while(i<w&&idx[i]==d->ucTransparent)i++;int start=i;while(i<w&&idx[i]!=d->ucTransparent){pixels[i-start]=pal[idx[i]];i++;}if(i>start)lcd.drawRGBBitmap(x+start,y,pixels,i-start,1);}}
}
static void stopGif(){if(decoder){if(gifOpened)decoder->close();delete decoder;decoder=nullptr;}gifOpened=false;activeGif=0;}
static bool startGif(int n){if(n==gifFailedId)return false;stopGif();decoder=new(std::nothrow) AnimatedGIF();if(!decoder){gifProblem=101;gifFailedId=n;return false;}decoder->begin(LITTLE_ENDIAN_PIXELS);char name[5];snprintf(name,sizeof(name),"%d",n);if(!decoder->open(name,originalOpen,originalClose,originalRead,originalSeek,originalDraw)){gifProblem=100+decoder->getLastError();gifFailedId=n;stopGif();return false;}gifOpened=true;if(decoder->getCanvasWidth()!=240||decoder->getCanvasHeight()!=240){gifProblem=102;gifFailedId=n;stopGif();return false;}activeGif=n;gifProblem=0;gifNextFrame=0;lcd.fillScreen(0);return true;}
static bool runGif(int n){if(n<1||n>13){stopGif();gifFailedId=0;return false;}if(activeGif!=n){if(n!=gifFailedId)gifFailedId=0;if(!startGif(n))return false;}uint32_t now=millis();if((int32_t)(now-gifNextFrame)<0)return true;int ms=100;int r=decoder->playFrame(false,&ms);gifNextFrame=now+constrain(ms*100/(int)theme.speed,20,4000);if(r<=0){int err=decoder->getLastError();if(r<0||(err!=GIF_SUCCESS&&err!=GIF_EMPTY_FRAME)){gifProblem=100+err;gifFailedId=n;stopGif();return false;}decoder->reset();}return true;}
static void layerView(int layer,int total,int x,int y,uint16_t c){char a[12],b[16];snprintf(a,sizeof(a),"%d",layer);snprintf(b,sizeof(b),"/ %d",total);int n=strlen(a);float scale=min(1.05f,55.0f/(n*18-4));if(n<=5){float start=x-(n*18-4)*scale/2;for(int i=0;i<n;i++)digit(a[i]-'0',start+i*18*scale,y-17,c,scale);}else centered(a,x,y-6,1,c);centered(b,x,y+19,1,c);}
static void etaView(int sec,int x,int y,uint16_t c){char a[12],b[12];int h=sec/3600,m=(sec%3600)/60;if(h){snprintf(a,sizeof(a),"%dh",h);snprintf(b,sizeof(b),"%02dm",m);}else{snprintf(a,sizeof(a),"%dm",m);strcpy(b,"STIMA");}centered(a,x,y-6,2,c);centered(b,x,y+15,1,c);}
static void fontCentered(const char* txt,int x,int y,const GFXfont* f,uint16_t c){
 canvas.setTextSize(1);canvas.setFont(f);canvas.setTextColor(c);canvas.setTextWrap(false);
 int16_t x1,y1;uint16_t w,h;canvas.getTextBounds(txt,0,0,&x1,&y1,&w,&h);
 canvas.setCursor(x-(int)w/2-x1,y-(int)h/2-y1);canvas.print(txt);canvas.setFont(nullptr);
}
static float eyeOpen(float t){float q=fmodf(t+0.7f,4.7f);return q<0.30f?max(0.06f,(float)fabsf(q-0.15f)/0.15f):1.f;}
static void livelyEye(float x,float y,float r,float eye,float look,uint16_t ink,uint16_t cream,float aspect=.58f){
 if(eye<.22f){strokeAA(x-r,y,x+r,y,1.8f,ink);return;}
 float ry=r*aspect*eye;
 // Elliptical open eye, softly covered edges.
 int x0=max(0,(int)floorf(x-r-1)),x1=min(239,(int)ceilf(x+r+1));
 int y0=max(canvas.top,(int)floorf(y-ry-1)),y1=min(canvas.top+15,(int)ceilf(y+ry+1));
 for(int yy=y0;yy<=y1;yy++)for(int xx=x0;xx<=x1;xx++){float u=(xx-x)/r,v=(yy-y)/ry;float d=sqrtf(u*u+v*v);
   if(d<1.f+0.8f/ry)canvas.aa(xx,yy,cream,constrain((1.f-d)*ry+.5f,0.f,1.f));
 }
 float pr=min(r*.40f,ry*.78f);circleAA(x+look*r*.22f,y,pr,ink);
 if(pr>2.f)circleAA(x+look*r*.22f-pr*.26f,y-pr*.28f,max(1.0f,pr*.25f),cream);
}
static void arrowHead(float x,float y,float direction,uint16_t c){
 float k=direction*8.f;strokeAA(x-k,y-5,x,y,1.6f,c);strokeAA(x-k,y+5,x,y,1.6f,c);
}
static void nozzleIcon(float x,float y,uint16_t ink,uint16_t metal){
 canvas.fillRoundRect(x-13,y-17,26,22,4,ink);canvas.fillRoundRect(x-9,y-13,18,14,3,metal);
 strokeAA(x-9,y+8,x+9,y+8,3,ink);strokeAA(x-7,y+9,x,y+19,2.5f,ink);strokeAA(x+7,y+9,x,y+19,2.5f,ink);
}
static void curved(float x0,float y0,float x1,float y1,float x2,float y2,float radius,uint16_t c){
 float px=x0,py=y0;for(int j=1;j<=16;j++){float f=j/16.f,g=1-f;float x=g*g*x0+2*g*f*x1+f*f*x2,y=g*g*y0+2*g*f*y1+f*f*y2;strokeAA(px,py,x,y,radius,c);px=x;py=y;}
}
static void bigNozzle(float x,float y,float k,uint16_t ink,uint16_t cream){
 canvas.fillRoundRect(x-19*k,y-27*k,38*k,34*k,6*k,ink);
 canvas.fillRoundRect(x-13*k,y-20*k,26*k,20*k,4*k,cream);
 strokeAA(x-16*k,y+11*k,x+16*k,y+11*k,3.8*k,ink);
 strokeAA(x-12*k,y+14*k,x,y+30*k,3.0*k,ink);
 strokeAA(x+12*k,y+14*k,x,y+30*k,3.0*k,ink);
}
static void filledNozzle(float x,float y,float k,uint16_t ink,uint16_t accent){
 canvas.fillRoundRect(x-16*k,y-30*k,32*k,30*k,5*k,ink);
 canvas.fillRoundRect(x-24*k,y+2*k,48*k,15*k,4*k,ink);
 canvas.fillTriangle(x-18*k,y+19*k,x+18*k,y+19*k,x,y+34*k,ink);
 strokeAA(x-9*k,y-21*k,x+9*k,y-21*k,1.9*k,accent);
}
static void gear(float x,float y,float a,float r,uint16_t ink){
 circleAA(x,y,r*.79,ink);
 for(int k=0;k<8;k++){float q=a+2*PI*k/8;strokeAA(x+(r*.7)*cosf(q),y+(r*.7)*sinf(q),x+r*cosf(q),y+r*sinf(q),r*.18,ink);}
}
static void miniArc(float x,float y,float w,float h,float rad,uint16_t c){curved(x-w,y,x,y-h,x+w,y,rad,c);}
static void faceArt(float t,Mode m,uint16_t ink,uint16_t cream,uint16_t gold){
 const float q=t*2*PI/4.f;float look=sinf(q);float breath=2*sinf(q);
 if(m==IDLE){ // Sleeping expression; floating bubble is original procedural art.
   miniArc(75,111,24,-6,3.8,ink);miniArc(165,111,24,-6,3.8,ink);
   circleAA(120,146,8,ink);
   float f=fmodf(t/2.f,1.f);float x=124+24*f,y=136-36*f;circleAA(x,y,7+8*f,cream);circleAA(x,y,4+8*f,rgb(255,123,44));
 }else if(m==COMPLETE){
   miniArc(75,100,26,34,4.7,ink);miniArc(165,100,26,34,4.7,ink);
   // broad happy smile, upper teeth and confetti
   curved(86,135,120,204,154,135,5.5,ink);curved(101,150,120,174,139,150,2.1,cream);
   for(int i=0;i<6;i++){float a=q+i*2*PI/6;float r=82+9*sinf(q+i);circleAA(120+r*cosf(a),120+r*sinf(a),3.7,i%2?gold:cream);}
 }else if(m==ERROR_STATE){
   livelyEye(75,110,30,eyeOpen(t),look*.6,ink,cream,1.02f);livelyEye(165,110,30,eyeOpen(t),look*.6,ink,cream,1.02f);
   strokeAA(48,73,81,64,3.6,ink);strokeAA(159,64,192,73,3.6,ink);
   circleAA(120,151,8,ink);float yy=133+24*fmodf(t,1.0f);circleAA(91,yy,4.8,rgb(104,208,255));
 }else{
   livelyEye(75,106+breath,29,eyeOpen(t),look,ink,cream,1.03f);livelyEye(165,106+breath,29,eyeOpen(t),look,ink,cream,1.03f);
   curved(48,71,75,60,101,70,2.6,ink);curved(139,70,165,60,192,71,2.6,ink);
   curved(103,149,120,167,137,149,2.5,ink);
 }
}
static void drawPhase(float t,const Status& s,uint16_t ink,uint16_t cream){
 const float q=t*2*PI/4.f;const uint16_t gold=rgb(255,236,36),orange=rgb(255,119,38);
 int m=(int)s.mode;
 if(m==HOMING){
   int dy=3*sinf(q);canvas.fillTriangle(55,107+dy,120,52+dy,185,107+dy,ink);
   canvas.fillRoundRect(77,102+dy,86,69,6,ink);
   canvas.fillRoundRect(108,133+dy,24,39,9,gold);canvas.fillRoundRect(112,137+dy,16,34,6,orange);
   // A small pulsing arrival mark, no ornamental frame.
   float r=3+2*sinf(q*2);circleAA(120,188,r,ink);
 }else if(m==LEVELING){
   float x=120+47*sinf(q),y=93+7*sinf(q*4);filledNozzle(x,y,.95,ink,gold);
   curved(56,167,120,187,184,167,4,ink);
   for(int i=0;i<5;i++){float xx=72+i*24;circleAA(xx,166+7*(1-fabsf((xx-120)/48)),2.6,gold);}
   strokeAA(x,y+33,x,163,1.6,gold);circleAA(x,163,4,gold);
 }else if(m==CLEANING){
   float x=120+48*sinf(q*2);filledNozzle(x,99,.9,ink,gold);
   curved(56,166,120,178,184,166,4.0,ink);
   for(int i=0;i<12;i++){float xx=62+10.5*i;strokeAA(xx,164,xx+4*sinf(q*4+i),144,2.5,ink);}
   for(int i=0;i<3;i++){float f=fmodf(t*.75f+i*.33f,1.f);circleAA(x+(i-1)*15*f,145-30*f,2.2,gold);}
 }else if(m==TOOLCHANGE){
   float b=7*sinf(q*2);filledNozzle(80,113-b,.68,ink,gold);filledNozzle(160,113+b,.68,ink,gold);
   char a[5],c[5];if(s.previousTool>=0&&s.previousTool<4)snprintf(a,sizeof(a),"T%d",s.previousTool+1);else strcpy(a,"T?");if(s.active>=0&&s.active<4)snprintf(c,sizeof(c),"T%d",s.active+1);else strcpy(c,"T?");
   fontCentered(a,80,65,&FreeSansBold12pt7b,ink);fontCentered(c,160,65,&FreeSansBold12pt7b,ink);
   strokeAA(80,167,160,167,3.8,gold);strokeAA(149,156,160,167,3.8,gold);strokeAA(149,178,160,167,3.8,gold);
 }else if(m==FLOW){
   filledNozzle(120,82,1,ink,gold);
   strokeAA(120,118,120,188,2.6,gold);
   float y=120+65*fmodf(t*1.1f,1.f);circleAA(120,y,6,gold);
 }else if(m==SWEEP){
   for(int x:{76,164}){float px=x,py=110;for(int j=1;j<=75;j++){float a=j*.23f+q*2,r=j*.31f;float xx=x+r*cosf(a),yy=110+r*sinf(a);strokeAA(px,py,xx,yy,1.6,ink);px=xx;py=yy;}}
   canvas.fillRoundRect(108,144,24,16,6,ink);
 }else if(m==FILCHECK||m==FILRETRACT||m==FILPUSH){
   const float sign=m==FILRETRACT?-1:1;
   strokeAA(120,48,120,192,4,gold);
   gear(78,116,q*sign*2,27,ink);gear(162,116,-q*sign*2,27,ink);
   circleAA(78,116,7,orange);circleAA(162,116,7,orange);
   if(m==FILCHECK){float y=136+12*sinf(q);circleAA(137,y,27,ink);circleAA(137,y,22,cream);circleAA(137,y,18,orange);strokeAA(155,y+18,172,y+36,4,ink);strokeAA(120,y-13,120,y+13,3,gold);}
   else{float y=72+96*(.5f+.5f*sinf(q*sign));circleAA(120,y,5,ink);strokeAA(105,m==FILRETRACT?60:180,120,m==FILRETRACT?47:193,2.7,gold);strokeAA(135,m==FILRETRACT?60:180,120,m==FILRETRACT?47:193,2.7,gold);}
 }else if(m==FILCUT){
   strokeAA(120,48,120,191,4,gold);
   float x=91+29*(.5f+.5f*sinf(q*2));
   canvas.fillTriangle(x-42,106,x+17,112,x-17,127,ink);canvas.fillRoundRect(x-45,102,24,18,3,ink);
   circleAA(120,115,3+2*sinf(q*2),cream);
 }else if(m==FILPURGE){
   filledNozzle(120,65,.66,ink,gold);
   float y=105+68*(.5f+.5f*sinf(q));strokeAA(120,91,120,y,4,ink);
   circleAA(120,y,4.5,ink);curved(103,179,120,193,137,179,2.1,ink);
 }else{
   bool bed=m==HEATBED;int i=bed?4:(s.active>=0&&s.active<4?s.active:0);char a[12]="-- C",b[12]="-- C";
   if(s.present[i]&&isfinite(s.temp[i]))snprintf(a,sizeof(a),"%d C",(int)lroundf(s.temp[i]));
   if(s.present[i]&&isfinite(s.target[i])&&s.target[i]>0)snprintf(b,sizeof(b),"%d C",(int)lroundf(s.target[i]));
   fontCentered(a,120,44,&FreeSansBold18pt7b,gold);fontCentered(b,120,194,&FreeSansBold18pt7b,gold);
   if(bed){curved(56,150,120,162,184,150,5,ink);
     for(int k=-1;k<=1;k++){float x=120+k*27;for(int j=0;j<12;j++){float y=78+j*5;strokeAA(x+5*sinf(q*2+j*.40f+k),y,x+5*sinf(q*2+(j+1)*.40f+k),y+5,1.7,ink);}}}
   else{filledNozzle(120,117,1.08,ink,gold);for(int k=-1;k<=1;k+=2){float x=120+k*45;curved(x,137,x+7*sinf(q),117,x,96,1.9,gold);}}
 }
}
static void render(float t,Status s){
 const uint16_t ink=rgb(29,20,16),cream=rgb(255,250,235),gold=rgb(255,235,26);
 int pr=s.progress;if(s.mode==DEMO)pr=64;float end=max(0,pr)*2*PI/100.f;
 const bool ring=(s.mode==DEMO||s.mode==PRINTING||s.mode==PAUSED);
 static Mode prior=SETUP;if(s.mode!=prior){prior=s.mode;viewSince=millis();}
 uint8_t available[3];int count=0;if((view.mask&1)&&pr>=0)available[count++]=1;if((view.mask&2)&&s.currentLayer>=0&&s.totalLayer>0)available[count++]=2;if((view.mask&4)&&s.remaining>=0)available[count++]=4;
 uint8_t shown=count?available[((millis()-viewSince)/(1000u*view.interval))%count]:0;
 for(int top=0;top<240;top+=TileCanvas::ROWS){canvas.top=top;uint16_t* p=canvas.pixels;
  for(int y=top;y<top+16;y++){int dy=y-120;for(int x=0;x<240;x++){int xx=x-120,d2=xx*xx+dy*dy;
   uint16_t c=d2<=14161?smoothPixel(x,y,d2):0;
   if(ring&&d2>=10000&&d2<=13689){float rr=sqrtf(d2),cover=5.f-fabsf(rr-109.f);float a=atan2f(xx,-dy);if(a<0)a+=2*PI;uint16_t r=(pr>0&&(a<=end||pr>=100))?gold:ink;c=TileCanvas::blend(c,r,constrain(cover,0.f,1.f));}
   *p++=c;}}
  if(ring){
   float look=sinf(t*2*PI/4.f);float mx=162+2*look,my=101+2*cosf(t*2*PI/4.f);
   livelyEye(66,102,30,s.mode==PAUSED?.05f:eyeOpen(t),look,ink,cream,1.04f);curved(40,65,66,50,91,65,3,ink);
   strokeAA(mx+28,my+33,mx+48,my+64,5.4,ink);circleAA(mx,my,41,ink);circleAA(mx,my,34,cream);
   if(shown==2)layerView(s.currentLayer,s.totalLayer,mx,my,ink);
   else if(shown==4)etaView(s.remaining,mx,my,ink);
   else{char n[8]="--";if(shown==1&&pr>=0)snprintf(n,sizeof(n),"%d%%",pr);fontCentered(n,mx,my,&FreeSansBold12pt7b,ink);}
   if(s.mode==PAUSED){strokeAA(111,153,111,170,3.6,ink);strokeAA(129,153,129,170,3.6,ink);fontCentered("PAUSA",120,189,&FreeSansBold9pt7b,ink);}
   else{curved(102,156,120,176,138,156,2.8,ink);if(shown==2)fontCentered("LAYER",120,190,&FreeSansBold9pt7b,ink);else if(shown==4)fontCentered("RESIDUO",120,190,&FreeSansBold9pt7b,ink);}
   if(s.mode!=DEMO&&s.active>=0&&s.active<4&&s.present[s.active]&&s.present[4]){char buf[26];snprintf(buf,sizeof(buf),"T%d %dC  B %dC",s.active+1,(int)lroundf(s.temp[s.active]),(int)lroundf(s.temp[4]));centered(buf,120,207,1,ink);}
  }else if(s.mode==IDLE||s.mode==SCREENSAVER||s.mode==ERROR_STATE||s.mode==COMPLETE)faceArt(t,s.mode,ink,cream,gold);
  else if(s.mode==SETUP||s.mode==OFFLINE){faceArt(t,SCREENSAVER,ink,cream,gold);fontCentered(s.mode==SETUP?"Wi-Fi":"OFFLINE",120,190,&FreeSansBold9pt7b,ink);}
  else drawPhase(t,s,ink,cream);
  lcd.drawRGBBitmap(0,top,canvas.pixels,240,16);
 }
}
void setup(){Serial.begin(115200);delay(250);const esp_partition_t* part=esp_ota_get_running_partition();Serial.printf("PopKnomi V1.0 PUBLIC | OTA=%s | heap=%u\n",part?part->label:"?",ESP.getFreeHeap());pinMode(BL_PIN,OUTPUT);digitalWrite(BL_PIN,LOW);SPI.begin(SCLK_PIN,-1,MOSI_PIN,CS_PIN);lcd.begin(LCD_HZ);lcd.setRotation(0);uint8_t madctl=0x48;lcd.sendCommand(0x36,&madctl,1);lcd.invertDisplay(true);lcd.fillScreen(0);digitalWrite(BL_PIN,HIGH);ledcSetup(0,12000,8);ledcAttachPin(BL_PIN,0);ledcWrite(0,255);
 loadConfig();Config c=getConfig();updatePalette(c.color);lcd.setRotation(c.rotation);renderedRotation=c.rotation;ledcWrite(0,map(c.brightness,0,100,0,255));Serial.printf("pkcfg=%d | marker=%c\n",storageReady,projectMarker[0]);
 lcd.fillScreen(rgb(255,0,0));delay(450);lcd.fillScreen(rgb(0,255,0));delay(450);lcd.fillScreen(rgb(0,0,255));delay(450);render(millis()/1000.f,getStatus());setupWiFi();}
void loop(){if(wifiReady){server.handleClient();if(pendingConnect&&(int32_t)(millis()-connectAt)>=0){pendingConnect=false;Config c=getConfig();if(c.admin[0]&&strcmp(c.admin,apPass)){strlcpy(apPass,c.admin,sizeof(apPass));WiFi.softAP(apName,apPass);}WiFi.disconnect(false,false);if(c.ssid[0])WiFi.begin(c.ssid,c.pass);Serial.printf("Connessione STA: %s\n",c.ssid);}if(WiFi.status()==WL_CONNECTED&&!mdnsReady){mdnsReady=MDNS.begin("popknomi");if(mdnsReady){MDNS.addService("http","tcp",80);Serial.printf("IP STA: %s\n",WiFi.localIP().toString().c_str());}}}
 Config c=getConfig();updatePalette(c.color);if(renderedRotation!=c.rotation){lcd.setRotation(c.rotation);renderedRotation=c.rotation;}Status s=getStatus();if(previewUntil&&(int32_t)(previewUntil-millis())>0){s.mode=previewMode;s.progress=previewMode==DEMO?64:previewMode==COMPLETE?100:previewMode==PAUSED?64:-1;if(previewMode==DEMO){s.currentLayer=84;s.totalLayer=240;s.remaining=8100;}if(previewMode==HEATBED||previewMode==HEATNOZZLE){int i=previewMode==HEATBED?4:0;s.present[i]=true;s.temp[i]=previewMode==HEATBED?43:164;s.target[i]=previewMode==HEATBED?60:210;s.active=0;}if(previewMode==TOOLCHANGE){s.previousTool=0;s.active=2;}}else previewUntil=0;if(!wifiReady){s.mode=ERROR_STATE;}
 // Standby timer uses actual printer state; never blanks while printing/heating/paused.
 static Mode lastActual=SETUP;Status actual=getStatus();uint32_t now=millis();if(actual.mode!=lastActual){lastActual=actual.mode;idleSince=now;}if(!idleSince)idleSince=now;
 bool idle=actual.mode==IDLE||actual.mode==COMPLETE;bool origPreview=gifPreviewUntil&&(int32_t)(gifPreviewUntil-now)>0;bool customPreview=previewUntil&&(int32_t)(previewUntil-now)>0;
 if(!origPreview)gifPreviewUntil=0;if(lastWake&&((int32_t)(lastWake-idleSince)>0))idleSince=lastWake;
 bool sleep=idle&&!origPreview&&!customPreview&&theme.standby&&now-idleSince>=uint32_t(theme.standby)*60000u;
 if(sleep!=screenSleeping){screenSleeping=sleep;ledcWrite(0,sleep?0:map(c.brightness,0,100,0,255));}else if(screenSleeping)ledcWrite(0,0);
 if(!screenSleeping){if(idle&&actual.mode==IDLE&&!origPreview&&!customPreview&&theme.screenSaver&&now-idleSince>=30000)s.mode=SCREENSAVER;
    int n=origPreview?gifPreview:(!customPreview&&theme.theme==1&&s.mode!=PRINTING&&s.mode!=DEMO&&s.mode<16?theme.mapping[s.mode]:0);
    if(origPreview&&gifFailedId&&gifFailedId!=n)gifFailedId=0;
    if(!runGif(n))render((now/1000.f)*(theme.speed/100.f),s);
 }else stopGif();static uint32_t last=0;if(millis()-last>3000){Serial.printf("V1.0 PUBLIC | %s | HTTP=%d | heap=%u | IP=%s\n",modeName(s.mode),s.http,ESP.getFreeHeap(),WiFi.localIP().toString().c_str());last=millis();}delay(activeGif?5:18);}
