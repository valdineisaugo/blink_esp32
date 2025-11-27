// Simulador de balança com servidor web para ajustar o peso via slider
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiManager.h> // https://github.com/tzapu/WiFiManager
#include <Preferences.h>

int pino2 = 2;
float peso = 0.0;
float incremento = 0.50;

WebServer server(80);

// HTML da página com um slider para ajustar o peso
const char index_html[] PROGMEM = R"rawliteral(
<!doctype html>
<html>
    <head>
        <meta charset="utf-8" />
        <meta name="viewport" content="width=device-width, initial-scale=1" />
        <title>Simulador de Balança</title>
        <style>
            body { font-family: Arial, Helvetica, sans-serif; margin: 20px; }
            .value { font-size: 2rem; margin-top: 10px; }
            .controls { margin-top: 20px; }
        </style>
    </head>
    <body>
        <h2>Simulador de Balança</h2>
        <p>Use o slider para ajustar o valor do peso (kg)</p>
        <div class="status">Rede: <span id="ssid">-</span> | IP: <span id="ip">-</span> | Auto: <span id="auto_state">-</span></div>
        <input id="slider" type="range" min="0" max="200" step="0.01" value="0" style="width: 100%">
        <div class="value">Peso: <span id="peso">0.00</span> kg</div>
        <div class="controls">
            <button id="auto">Continuar simulação</button>
        </div>

        <script>
            const slider = document.getElementById('slider');
            const pesoSpan = document.getElementById('peso');
            const autoBtn = document.getElementById('auto');
            let autoMode = false;

            function updateFromServer() {
                fetch('/get')
                    .then(r => r.json())
                    .then(j => {
                        pesoSpan.innerText = Number(j.peso).toFixed(2);
                        if (!slider.dragging) slider.value = j.peso;
                    })
                    .catch(e => console.log('get error', e));
            }

            function updateStatus() {
                fetch('/status')
                    .then(r => r.json())
                    .then(s => {
                        document.getElementById('ssid').innerText = s.ssid || '-';
                        document.getElementById('ip').innerText = s.ip || '-';
                        autoMode = s.auto === 1;
                        autoBtn.innerText = autoMode ? 'Parar simulação' : 'Continuar simulação';
                        document.getElementById('auto_state').innerText = autoMode ? 'ON' : 'OFF';
                    })
                    .catch(e => console.log('status error', e));
            }

            // initial poll
            updateFromServer();
            updateStatus();
            setInterval(() => { updateFromServer(); updateStatus(); }, 500);

            // slider action: set weight on server
            slider.addEventListener('input', (e) => {
                slider.dragging = true;
                let v = e.target.value;
                pesoSpan.innerText = Number(v).toFixed(2);
            });

            slider.addEventListener('change', (e) => {
                const v = Number(e.target.value).toFixed(2);
                fetch('/set?value=' + v).then(() => {
                    slider.dragging = false;
                });
            });

            autoBtn.addEventListener('click', () => {
                fetch('/auto')
                    .then(r => r.text())
                    .then(txt => {
                        autoMode = txt === '1';
                        autoBtn.innerText = autoMode ? 'Parar simulação' : 'Continuar simulação';
                    })
                    .catch(e => console.log('auto error', e));
            });
        </script>
    </body>
</html>
)rawliteral";

bool autoSim = true;
// Preferences (NVS) to persist weight and auto mode between reboots
Preferences preferences;

const char PREF_NAMESPACE[] = "simulator";
const char PREF_KEY_PESO[] = "peso";    // float
const char PREF_KEY_AUTOSIM[] = "auto"; // bool (0/1)

void handleRoot()
{
        // add a small status object to the page using JS fetch (value will be read from /get and /status)
        server.send_P(200, "text/html", index_html);
}

// Atualiza o valor do peso via query string: /set?value=12.34
void handleSet()
{
        if (server.hasArg("value")) {
                String v = server.arg("value");
                peso = v.toFloat();
                // quando usuário ajusta via slider, pausamos a simulação automática
                incremento = 0.0;
                // persist updated peso
                preferences.putFloat(PREF_KEY_PESO, peso);
                server.send(200, "text/plain", "OK");
        } else {
                server.send(400, "text/plain", "missing value");
        }
}

void handleGet()
{
        char buff[32];
        sprintf(buff, "{\"peso\":%.2f}", peso);
        server.send(200, "application/json", buff);
}

// returns JSON with ip, ssid and autoSim state
void handleStatus()
{
    char buff[128];
    String ssid = WiFi.SSID();
    sprintf(buff, "{\"ssid\":\"%s\",\"ip\":\"%s\",\"auto\":%d}", ssid.c_str(), WiFi.localIP().toString().c_str(), autoSim ? 1 : 0);
    server.send(200, "application/json", buff);
}

// Toggle auto simulation on/off. returns "1" when auto enabled, "0" when disabled
void handleAuto()
{
        autoSim = !autoSim;
        if (autoSim && incremento == 0.0) incremento = 0.50; // resume increment if paused
        // persist new autoSim state
        preferences.putInt(PREF_KEY_AUTOSIM, autoSim ? 1 : 0);
        server.send(200, "text/plain", autoSim ? "1" : "0");
}

void setup()
{
        pinMode(pino2, OUTPUT);
        Serial.begin(9600);

        // WiFiManager: tentará fazer autoconnect usando saved credentials
        WiFiManager wm;
        // if connection fails it starts an access point with the specified name
        if (!wm.autoConnect("ESP32_Simulator_AP")) {
                Serial.println("Failed to connect and hit timeout");
                // reset and try again, or continue with no wifi
                // ESP.restart();
        }

        Serial.print("IP address: ");
        Serial.println(WiFi.localIP());

        // Open NVS and restore persisted values
        preferences.begin(PREF_NAMESPACE, false);
        peso = preferences.getFloat(PREF_KEY_PESO, 0.0f);
        autoSim = preferences.getInt(PREF_KEY_AUTOSIM, 1) != 0;

        // Web server routes
        server.on("/", HTTP_GET, handleRoot);
        server.on("/set", HTTP_GET, handleSet);
        server.on("/get", HTTP_GET, handleGet);
        server.on("/status", HTTP_GET, handleStatus);
        server.on("/auto", HTTP_GET, handleAuto);
        server.begin();
}

void loop()
{
        // process HTTP requests
        server.handleClient();

        // Formatar e enviar o peso no formato D0000.00<CR>
        char buffer[12];
        sprintf(buffer, "D%07.2f\r", peso);
        Serial.print(buffer);

        // Atualizar peso automático se habilitado
        if (autoSim) {
                peso += incremento;

                // Inverter direção quando atingir limites
                if (peso >= 200.0)
                {
                        incremento = -0.50;
                }
                else if (peso <= 0.0)
                {
                        peso = 0.0;
                        incremento = 0.50;
                }
        }

        delay(100); // ajustar taxa de envio
}
