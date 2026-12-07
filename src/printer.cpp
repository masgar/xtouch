#include "printer.h"
#include "cloud.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <deque>

#ifdef XT_DEBUG_SHOT
#define LOGF(...) ((void)0)
#else
#define LOGF(...) Serial.printf(__VA_ARGS__)
#endif

static SemaphoreHandle_t mtx;
static PrinterState st;
static AmsState ams;
static std::deque<String> outbox;      // JSON payloads waiting to be published
static Config conf;
static String topicReport, topicRequest;
static uint32_t seq = 0;
static uint32_t lastReport = 0;
static volatile uint32_t pushAllAt = 0;   // millis() deadline of the post-command state refresh, 0 = none
static volatile bool rejected = false;

// The P1 series should not be asked for the full state often.
static const uint32_t PUSHALL_PERIOD = 5 * 60 * 1000;
static const uint32_t PUSHALL_RETRY = 60 * 1000;      // while the state is still unknown
static const uint32_t PUSHALL_MIN_GAP = 30 * 1000;    // between refreshes caused by commands

static bool ready() { return st.connected && st.job != JobState::Unknown; }   // call with the lock held

static WiFiClientSecure tls;
static PubSubClient mqtt(tls);

struct Lock {
    Lock() { xSemaphoreTake(mtx, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(mtx); }
};

// ---------- outgoing ----------

static void enqueue(const JsonDocument &doc) {
    String out;
    serializeJson(doc, out);
    Lock l;
    bool refresh = !doc["pushing"].isNull();
    if (!refresh && !ready()) return;           // never queue a command to be sent later, blind
    if (outbox.size() < 32) outbox.push_back(out);
    if (!refresh) pushAllAt = millis() + 800;   // ask for the full state after a command (rate limited)
}

static String nextSeq() { return String(++seq); }

static void sendGcode(const String &gcode) {
    JsonDocument d;
    d["print"]["sequence_id"] = nextSeq();
    d["print"]["command"] = "gcode_line";
    d["print"]["param"] = gcode;
    enqueue(d);
}

static void sendPrintCmd(const char *cmd, const char *param = "") {
    JsonDocument d;
    d["print"]["sequence_id"] = nextSeq();
    d["print"]["command"] = cmd;
    d["print"]["param"] = param;
    enqueue(d);
}

static void requestPushAll() {
    JsonDocument d;
    d["pushing"]["sequence_id"] = nextSeq();
    d["pushing"]["command"] = "pushall";
    d["pushing"]["version"] = 1;
    d["pushing"]["push_target"] = 1;
    enqueue(d);
}

void printer::home() { sendGcode("G28\n"); }

void printer::move(char axis, float mm) {
    // Same sequence Bambu Studio uses: lift soft limits, relative mode, move, restore.
    float feed = (axis == 'Z') ? 600 : 3000;
    String g = "M211 S \nM211 X1 Y1 Z1\nM1002 push_ref_mode\nG91 \nG1 ";
    g += axis;
    g += String(mm, 1);
    g += " F" + String((int)feed) + " \nM1002 pop_ref_mode\nM211 R\n";
    sendGcode(g);
}

void printer::setNozzleTarget(int c) { sendGcode("M104 S" + String(constrain(c, 0, 300)) + "\n"); }
void printer::setBedTarget(int c) { sendGcode("M140 S" + String(constrain(c, 0, 120)) + "\n"); }

void printer::setFan(int index, int percent) {
    int s = constrain(percent, 0, 100) * 255 / 100;
    sendGcode("M106 P" + String(index) + " S" + String(s) + "\n");
}

void printer::setSpeedLevel(int level) { sendPrintCmd("print_speed", String(constrain(level, 1, 4)).c_str()); }

void printer::setLight(bool on) {
    JsonDocument d;
    d["system"]["sequence_id"] = nextSeq();
    d["system"]["command"] = "ledctrl";
    d["system"]["led_node"] = "chamber_light";
    d["system"]["led_mode"] = on ? "on" : "off";
    d["system"]["led_on_time"] = 500;
    d["system"]["led_off_time"] = 500;
    d["system"]["loop_times"] = 0;
    d["system"]["interval_time"] = 0;
    enqueue(d);
    Lock l;
    if (ready()) st.light = on;         // optimistic; the next report confirms it
}

// Same messages Bambu Studio sends (captured on a P1S with one AMS)
static void changeFilament(int amsId, int slot, int target, int currTemp, int tarTemp) {
    JsonDocument d;
    d["print"]["sequence_id"] = nextSeq();
    d["print"]["command"] = "ams_change_filament";
    d["print"]["ams_id"] = amsId;
    d["print"]["slot_id"] = slot;
    d["print"]["target"] = target;
    d["print"]["curr_temp"] = currTemp;
    d["print"]["tar_temp"] = tarTemp;
    enqueue(d);
}

void printer::loadFilament(int amsId, int slot, int nozzleTemp) {
    if (amsId < 0 || amsId > 3 || slot < 0 || slot > 3) return;
    changeFilament(amsId, slot, amsId * 4 + slot, -1, nozzleTemp);
}

void printer::loadExternal(int nozzleTemp) { changeFilament(254, 0, 254, -1, nozzleTemp); }

void printer::amsControl(const char *action) { sendPrintCmd("ams_control", action); }

void printer::unloadFilament(int nozzleTemp) { changeFilament(0, 255, 255, nozzleTemp, nozzleTemp); }

void printer::pause() { sendPrintCmd("pause"); }
void printer::resume() { sendPrintCmd("resume"); }
void printer::stop() { sendPrintCmd("stop"); }

// Same message Bambu Studio sends to print a file from the SD card (captured on a P1S)
void printer::startPrint(const PrintJob &job) {
    String base = job.file;
    if (base.endsWith(".3mf")) base.remove(base.length() - 4);
    if (base.endsWith(".gcode")) base.remove(base.length() - 6);

    JsonDocument d;
    JsonObject p = d["print"].to<JsonObject>();
    p["sequence_id"] = nextSeq();
    p["command"] = "project_file";
    p["param"] = "Metadata/plate_" + String(job.plate) + ".gcode";
    p["url"] = String("file:///sdcard/") + (job.inCache ? "cache/" : "") + job.file;
    p["file"] = base + ".gcode.3mf";
    p["subtask_name"] = base;
    p["md5"] = "from_sd_card";
    p["project_id"] = "0";
    p["profile_id"] = "0";
    p["task_id"] = "0";
    p["subtask_id"] = "0";
    p["bed_type"] = "auto";
    p["bed_leveling"] = job.leveling;
    p["auto_bed_leveling"] = job.leveling ? 1 : 0;
    p["timelapse"] = job.timelapse;
    p["flow_cali"] = false;
    p["vibration_cali"] = false;
    p["layer_inspect"] = true;
    p["extrude_cali_flag"] = 2;
    p["extrude_cali_manual_mode"] = 0;
    p["nozzle_offset_cali"] = 2;
    p["cfg"] = "0";
    p["use_ams"] = job.tray >= 0;
    // One entry per filament of the project, which is unknown here: map them all to the chosen one
    JsonArray map = p["ams_mapping"].to<JsonArray>();
    JsonArray map2 = p["ams_mapping2"].to<JsonArray>();
    for (int i = 0; i < 16; i++) {
        map.add(job.tray);
        JsonObject m = map2.add<JsonObject>();
        m["ams_id"] = job.tray >= 0 ? job.tray / 4 : 255;
        m["slot_id"] = job.tray >= 0 ? job.tray % 4 : 0;
    }
    enqueue(d);
}

// ---------- incoming ----------

static int pctFromFan(JsonVariantConst v) {
    // Reported as a string "0".."15" (steps of ~6.67%)
    int raw = v.is<const char *>() ? atoi(v.as<const char *>()) : v.as<int>();
    return constrain(raw, 0, 15) * 100 / 15;
}

static JobState parseJob(const char *s) {
    if (!strcmp(s, "IDLE")) return JobState::Idle;
    if (!strcmp(s, "PREPARE")) return JobState::Prepare;
    if (!strcmp(s, "RUNNING")) return JobState::Running;
    if (!strcmp(s, "PAUSE")) return JobState::Pause;
    if (!strcmp(s, "FINISH")) return JobState::Finish;
    if (!strcmp(s, "FAILED")) return JobState::Failed;
    return JobState::Unknown;
}

static void onMessage(char *, uint8_t *payload, unsigned int len) {
    LOGF("[mqtt] message %u bytes\n", len);
    static JsonDocument filter;
    if (filter.isNull()) {
        JsonObject f = filter["print"].to<JsonObject>();
        for (const char *k : {"nozzle_temper", "nozzle_target_temper", "bed_temper", "bed_target_temper",
                              "chamber_temper", "mc_percent", "mc_remaining_time", "layer_num",
                              "total_layer_num", "gcode_state", "subtask_name", "spd_lvl", "command", "param", "result", "ams_status", "stg_cur", "hw_switch_state", "print_error",
                              "cooling_fan_speed", "big_fan1_speed", "big_fan2_speed", "wifi_signal", "msg"})
            f[k] = true;
        f["lights_report"][0] = true;
        amsFilter(f);
    }
    JsonDocument doc;
    DeserializationError je = deserializeJson(doc, payload, len, DeserializationOption::Filter(filter));
    if (je) { LOGF("[mqtt] json error: %s\n", je.c_str()); return; }
    JsonObjectConst p = doc["print"];
    if (p.isNull()) return;

    Lock l;
    lastReport = millis();
    st.connected = true;
    amsParse(ams, p, p["msg"] == 0);
    if (!p["nozzle_temper"].isNull()) st.nozzle = p["nozzle_temper"].as<float>();
    if (!p["nozzle_target_temper"].isNull()) st.nozzleTarget = p["nozzle_target_temper"].as<float>();
    if (!p["bed_temper"].isNull()) st.bed = p["bed_temper"].as<float>();
    if (!p["bed_target_temper"].isNull()) st.bedTarget = p["bed_target_temper"].as<float>();
    if (!p["chamber_temper"].isNull()) st.chamber = p["chamber_temper"].as<float>();
    if (!p["mc_percent"].isNull()) st.progress = p["mc_percent"].as<int>();
    if (!p["mc_remaining_time"].isNull()) st.remainingMin = p["mc_remaining_time"].as<int>();
    if (!p["layer_num"].isNull()) st.layer = p["layer_num"].as<int>();
    if (!p["total_layer_num"].isNull()) st.totalLayers = p["total_layer_num"].as<int>();
    if (!p["spd_lvl"].isNull()) st.speedLevel = p["spd_lvl"].as<int>();
    if (!p["ams_status"].isNull()) st.amsStatus = p["ams_status"].as<int>();
    if (!p["print_error"].isNull()) st.printError = p["print_error"].as<uint32_t>();
    if (!p["stg_cur"].isNull()) st.stage = p["stg_cur"].as<int>();
    if (!p["hw_switch_state"].isNull()) st.filamentInHead = p["hw_switch_state"].as<int>() == 1;
    // The reply to a speed change arrives at once, the new spd_lvl only with a later full report
    if (!strcmp(p["command"] | "", "print_speed") && !strcmp(p["result"] | "", "success")) {
        int level = atoi(p["param"] | "");
        if (level >= 1 && level <= 4) st.speedLevel = level;
    }
    if (!p["cooling_fan_speed"].isNull()) st.fanPart = pctFromFan(p["cooling_fan_speed"]);
    if (!p["big_fan1_speed"].isNull()) st.fanAux = pctFromFan(p["big_fan1_speed"]);
    if (!p["big_fan2_speed"].isNull()) st.fanChamber = pctFromFan(p["big_fan2_speed"]);
    if (p["gcode_state"].is<const char *>()) st.job = parseJob(p["gcode_state"]);
    if (p["subtask_name"].is<const char *>()) strlcpy(st.jobName, p["subtask_name"], sizeof(st.jobName));
    if (p["wifi_signal"].is<const char *>()) st.wifiDbm = atoi(p["wifi_signal"]);
    for (JsonObjectConst o : p["lights_report"].as<JsonArrayConst>())
        if (!strcmp(o["node"] | "", "chamber_light")) st.light = !strcmp(o["mode"] | "", "on");
}

// ---------- network task ----------

bool printer::authRejected() { return rejected; }

static void setOffline() {
    Lock l;
    st.connected = false;
    st.job = JobState::Unknown;     // lock the commands until a full report arrives
    outbox.clear();
}

static bool connectMqtt() {
    String clientId = "xtouch-" + String((uint32_t)ESP.getEfuseMac(), HEX);
    LOGF("[mqtt] connecting to %s:8883 (heap %u)\n", conf.cloud ? cloud::MQTT_HOST : conf.printerIp.c_str(), ESP.getFreeHeap());
    const char *user = conf.cloud ? conf.cloudUser.c_str() : "bblp";
    const char *pass = conf.cloud ? conf.cloudToken.c_str() : conf.accessCode.c_str();
    static int refusals = 0;
    if (!mqtt.connect(clientId.c_str(), user, pass)) {
        char err[100] = "";
        tls.lastError(err, sizeof err);
        LOGF("[mqtt] connect failed: state=%d tls=\"%s\"\n", mqtt.state(), err);
        bool refused = mqtt.state() == MQTT_CONNECT_BAD_CREDENTIALS || mqtt.state() == MQTT_CONNECT_UNAUTHORIZED;
        refusals = refused ? refusals + 1 : 0;
        if (conf.cloud && refusals >= 3) rejected = true;
        return false;
    }
    refusals = 0;
    // MALLOC_CAP_8BIT: the RAM that malloc() can really use (ESP.getFreeHeap() also counts instruction RAM)
    LOGF("[mem] free %u, lowest %u, largest block %u, net stack left %u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
         (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
         (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    LOGF("[mqtt] connected, subscribing %s\n", topicReport.c_str());
    mqtt.subscribe(topicReport.c_str());
    requestPushAll();
    return true;
}

static void netTask(void *) {
    uint32_t lastTry = 0, lastPushAll = 0;
    for (;;) {
        if (WiFi.status() != WL_CONNECTED) {
            setOffline();
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        if (!mqtt.connected()) {
            setOffline();
            if (millis() - lastTry > 5000 || lastTry == 0) {
                lastTry = millis();
                if (connectMqtt()) lastPushAll = millis();
            }
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        mqtt.loop();

        bool known, silent;
        {
            Lock l;
            silent = st.connected && millis() - lastReport > 90000;
            known = ready() && !silent;
        }
        if (silent) setOffline();

        // P1 printers only send deltas: the full state is requested after a command, now and then,
        // and until it has been received once.
        uint32_t since = millis() - lastPushAll;
        bool afterCommand = pushAllAt && (int32_t)(millis() - pushAllAt) >= 0 && since > PUSHALL_MIN_GAP;
        if (afterCommand || since > (known ? PUSHALL_PERIOD : PUSHALL_RETRY)) {
            pushAllAt = 0;
            lastPushAll = millis();
            requestPushAll();
        }

        for (;;) {
            String msg;
            {
                Lock l;
                if (outbox.empty()) break;
                msg = outbox.front();
                outbox.pop_front();
            }
            mqtt.publish(topicRequest.c_str(), msg.c_str());
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

PrinterState printer::state() {
    Lock l;
    PrinterState copy = st;
    copy.ready = ready();
    return copy;
}

void printer::amsState(AmsState &out) {
    Lock l;
    out = ams;
}

void printer::begin(const Config &c) {
    conf = c;
    mtx = xSemaphoreCreateMutex();
    topicReport = "device/" + c.serial + "/report";
    topicRequest = "device/" + c.serial + "/request";
    if (c.cloud) tls.setCACert(cloud::CA);   // the token goes over the internet: check who gets it
    else tls.setInsecure();                  // the printer uses a self-signed certificate
    tls.setTimeout(5);
    mqtt.setServer(c.cloud ? cloud::MQTT_HOST : conf.printerIp.c_str(), 8883);
    LOGF("[mqtt] buffer %s\n", mqtt.setBufferSize(16384) ? "ok" : "ALLOC FAILED");
    mqtt.setKeepAlive(30);
    mqtt.setSocketTimeout(4);          // below the 5 s task watchdog: the CONNACK wait does not sleep
    mqtt.setCallback(onMessage);
}

// Separate from begin(): the TLS handshake needs a lot of RAM and must not compete with the UI being built.
void printer::start() { xTaskCreatePinnedToCore(netTask, "net", 12288, nullptr, 1, nullptr, 0); }
