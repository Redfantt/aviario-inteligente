#define TINY_GSM_MODEM_SIM800
#define TINY_GSM_RX_BUFFER 1024

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiManager.h>
#include <TinyGsmClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include "DHT.h"
#include <math.h>
#include "config.h"

// ===============================
// PINOS DA LILYGO / TTGO T-CALL
// ===============================

#define MODEM_RST        5
#define MODEM_PWRKEY     4
#define MODEM_POWER_ON   23
#define MODEM_TX         27
#define MODEM_RX         26

HardwareSerial SerialAT(1);
TinyGsm modem(SerialAT);
Preferences preferences;

// ===============================
// API ALWAYSDATA
// ===============================

const char API_URL[] =AVIARIO_API_URL;

// ===============================
// CONFIGURACOES DO SISTEMA
// ===============================

const char NUMERO_PADRAO[] = AVIARIO_NUMERO_PADRAO;

const bool SINCRONIZAR_API_NO_SETUP = true;
const bool SINCRONIZAR_API_PERIODICAMENTE = true;
const unsigned long INTERVALO_SYNC = 60UL * 1000UL; // 1 minuto para teste de sincronizacao periodica
unsigned long ultimaSincronizacao = 0;
unsigned long contadorSincronizacaoPeriodica = 0;

const bool DEBUG_AT = false;
const bool MOSTRAR_JSON_API = true;
const bool MOSTRAR_TEMPERATURA_AUTOMATICA = false; // false evita imprimir temperatura sem parar no monitor serial

// Rede temporaria criada pelo ESP32 para configurar Wi-Fi
const char WIFI_CONFIG_AP[] = "Aviario-Config";
const char WIFI_CONFIG_PASS[] = AVIARIO_WIFI_CONFIG_PASS;

// ===============================
// DHT11
// ===============================


const bool SENSOR_DHT_ATIVO = true;

#define DHT_PIN 13
#define DHT_TYPE DHT11

DHT dht(DHT_PIN, DHT_TYPE);

const float LIMITE_TEMPERATURA_C = 31.90;
const float HISTERESE_TEMPERATURA_C = 0.50;

const unsigned long INTERVALO_LEITURA_TEMPERATURA = 5000UL;
unsigned long ultimaLeituraTemperatura = 0;

const unsigned long INTERVALO_REENVIO_ALERTA = 30UL * 60UL * 1000UL;
bool alertaTemperaturaAtivo = false;
unsigned long ultimoAlertaTemperatura = 0;

// ===============================
// MENU
// ===============================

void mostrarMenu() {
  Serial.println();
  Serial.println("===== MENU =====");
  Serial.println("a - Atualizar lista pela API via Wi-Fi");
  Serial.println("l - Listar telefones salvos");
  Serial.println("s - Enviar SMS de teste para lista local");
  Serial.println("t - Mostrar temperatura e umidade");
  Serial.println("e - Simular alerta de temperatura alta");
  Serial.println("w - Apagar Wi-Fi salvo e abrir configuracao novamente");
  Serial.println("Digite uma opcao:");
}

// ===============================
// LIGAR MODEM
// ===============================

void ligarModem() {
  pinMode(MODEM_POWER_ON, OUTPUT);
  digitalWrite(MODEM_POWER_ON, HIGH);

  pinMode(MODEM_RST, OUTPUT);
  digitalWrite(MODEM_RST, HIGH);

  pinMode(MODEM_PWRKEY, OUTPUT);
  digitalWrite(MODEM_PWRKEY, HIGH);
  delay(100);
  digitalWrite(MODEM_PWRKEY, LOW);
  delay(1000);
  digitalWrite(MODEM_PWRKEY, HIGH);

  delay(5000);
}

// ===============================
// MEMORIA LOCAL
// ===============================

String lerListaLocal() {
  preferences.begin("aviario", false);

  String lista = preferences.getString("phones", "");

  if (lista.length() == 0) {
    lista = NUMERO_PADRAO;
    preferences.putString("phones", lista);
    Serial.println("Memoria local criada com numero padrao.");
  }

  preferences.end();
  return lista;
}

void salvarListaLocal(String novaLista) {
  novaLista.trim();

  if (novaLista.length() == 0) {
    Serial.println("Lista recebida vazia. Mantendo lista local atual.");
    return;
  }

  String listaAtual = lerListaLocal();

  if (novaLista == listaAtual) {
    Serial.println("Lista local ja esta atualizada. Nada foi alterado.");
    return;
  }

  preferences.begin("aviario", false);
  preferences.putString("phones", novaLista);
  preferences.end();

  Serial.println("Lista local atualizada na memoria flash.");
}

void imprimirLista(String lista) {
  Serial.println("Lista de telefones local:");

  int inicio = 0;
  int contador = 1;

  while (true) {
    int fim = lista.indexOf(',', inicio);
    String numero;

    if (fim == -1) {
      numero = lista.substring(inicio);
    } else {
      numero = lista.substring(inicio, fim);
    }

    numero.trim();

    if (numero.length() > 0) {
      Serial.print(contador);
      Serial.print(" - ");
      Serial.println(numero);
      contador++;
    }

    if (fim == -1) {
      break;
    }

    inicio = fim + 1;
  }
}

// ===============================
// UTILITARIOS AT
// ===============================

void limparSerialAT() {
  while (SerialAT.available()) {
    SerialAT.read();
  }
}

String lerSerialATPor(unsigned long timeoutMs, bool pararAoFinalizar = true) {
  String resposta = "";
  unsigned long inicio = millis();
  unsigned long ultimoDado = millis();

  while (millis() - inicio < timeoutMs) {
    while (SerialAT.available()) {
      char c = SerialAT.read();
      resposta += c;
      ultimoDado = millis();
    }

    if (pararAoFinalizar) {
      if (resposta.indexOf("\r\nOK\r\n") != -1 ||
          resposta.indexOf("\r\nERROR\r\n") != -1 ||
          resposta.indexOf("+CME ERROR") != -1 ||
          resposta.indexOf("+CMS ERROR") != -1) {
        break;
      }
    }

    if (resposta.length() > 0 && millis() - ultimoDado > 1500UL) {
      break;
    }

    delay(10);
  }

  return resposta;
}

String enviarATComResposta(const String &comando, unsigned long timeoutMs, bool imprimir = false) {
  limparSerialAT();

  bool mostrarAT = imprimir || DEBUG_AT;

  if (mostrarAT) {
    Serial.print(">> ");
    Serial.println(comando);
  }

  SerialAT.print(comando);
  SerialAT.print("\r\n");

  String resposta = lerSerialATPor(timeoutMs, true);

  if (mostrarAT) {
    Serial.println("<<");
    Serial.println(resposta);
  }

  return resposta;
}

bool enviarATOK(const String &comando, unsigned long timeoutMs, bool imprimir = false) {
  String resposta = enviarATComResposta(comando, timeoutMs, imprimir);

  return resposta.indexOf("\r\nOK\r\n") != -1 ||
         resposta.endsWith("OK\r\n") ||
         resposta.indexOf("OK") != -1;
}

// ===============================
// INICIALIZAR MODEM
// ===============================

bool inicializarModem() {
  Serial.println("Inicializando modem...");

  if (modem.init()) {
    Serial.println("Modem inicializado.");
    return true;
  }

  Serial.println("modem.init() falhou. Tentando modem.restart()...");

  if (modem.restart()) {
    Serial.println("Modem reiniciado com sucesso.");
    return true;
  }

  Serial.println("ERRO: modem nao respondeu.");
  return false;
}

// ===============================
// CONECTAR NA REDE GSM PARA SMS
// ===============================

bool conectarRedeGSM() {
  Serial.println("Aguardando rede GSM...");

  for (int tentativa = 1; tentativa <= 3; tentativa++) {
    Serial.print("Tentativa GSM ");
    Serial.print(tentativa);
    Serial.println(" de 3");

    if (modem.waitForNetwork(90000L)) {
      Serial.println("Conectado na rede GSM.");

      int sinal = modem.getSignalQuality();
      Serial.print("Qualidade do sinal: ");
      Serial.println(sinal);

      return true;
    }

    Serial.println("Ainda nao conectou na rede GSM.");
    Serial.println("Aguardando 10 segundos antes de tentar novamente...");
    delay(10000);
  }

  Serial.println("ERRO: nao conectou na rede GSM apos 3 tentativas.");
  return false;
}

// ===============================
// WI-FI COM PORTAL DE CONFIGURACAO
// ===============================

bool conectarWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("Wi-Fi ja conectado.");
    Serial.print("IP local: ");
    Serial.println(WiFi.localIP());
    return true;
  }

  Serial.println();
  Serial.println("Tentando conectar ao Wi-Fi salvo...");

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);

  WiFiManager wm;

  wm.setConfigPortalTimeout(180);
  wm.setConnectTimeout(25);
  wm.setBreakAfterConfig(true);

  Serial.println("Se nao houver Wi-Fi salvo, o ESP32 criara a rede:");
  Serial.print("Rede: ");
  Serial.println(WIFI_CONFIG_AP);
  Serial.print("Senha: ");
  Serial.println(WIFI_CONFIG_PASS);
  Serial.println("Depois acesse: http://192.168.4.1");

  bool conectado = wm.autoConnect(WIFI_CONFIG_AP, WIFI_CONFIG_PASS);

  if (!conectado) {
    Serial.println("ERRO: Wi-Fi nao configurado ou tempo do portal esgotado.");
    Serial.println("Usando lista local salva.");
    return false;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("Wi-Fi conectado.");
    Serial.print("SSID: ");
    Serial.println(WiFi.SSID());
    Serial.print("IP local: ");
    Serial.println(WiFi.localIP());
    return true;
  }

  Serial.println("ERRO: Wi-FiManager retornou, mas Wi-Fi nao ficou conectado.");
  return false;
}

void resetarWiFiSalvo() {
  Serial.println();
  Serial.println("Apagando credenciais Wi-Fi salvas...");

  WiFiManager wm;
  wm.resetSettings();

  WiFi.disconnect(true, true);
  delay(1000);

  Serial.println("Wi-Fi apagado. Reiniciando ESP32...");
  delay(2000);
  ESP.restart();
}

// ===============================
// SINCRONIZAR TELEFONES COM API VIA WI-FI
// ===============================

void imprimirTempoSincronizacao(unsigned long inicioSync) {
  unsigned long duracao = millis() - inicioSync;

  Serial.print("Tempo de sincronizacao: ");
  Serial.print(duracao);
  Serial.println(" ms");
}

bool sincronizarTelefones() {
  Serial.println();
  Serial.println("Atualizando lista pela API via Wi-Fi...");

  unsigned long inicioSync = millis();

  if (!conectarWiFi()) {
    Serial.println("Sem Wi-Fi. Usando lista local salva.");
    imprimirLista(lerListaLocal());
    imprimirTempoSincronizacao(inicioSync);
    return false;
  }

  HTTPClient http;

  Serial.print("Chamando API: ");
  Serial.println(API_URL);

  http.begin(API_URL);
  http.setTimeout(30000);

  int statusCode = http.GET();

  Serial.print("Status HTTP: ");
  Serial.println(statusCode);

  if (statusCode != 200) {
    Serial.println("API nao retornou 200. Mantendo lista local.");
    http.end();
    imprimirLista(lerListaLocal());
    imprimirTempoSincronizacao(inicioSync);
    return false;
  }

  String resposta = http.getString();
  http.end();

  if (MOSTRAR_JSON_API) {
    Serial.println("Corpo da resposta da API:");
    Serial.println(resposta);
  }

  JsonDocument doc;
  DeserializationError jsonErro = deserializeJson(doc, resposta);

  if (jsonErro) {
    Serial.print("ERRO ao ler JSON: ");
    Serial.println(jsonErro.c_str());

    Serial.println("Mantendo lista local.");
    imprimirLista(lerListaLocal());
    imprimirTempoSincronizacao(inicioSync);
    return false;
  }

  JsonArray phones = doc["phones"].as<JsonArray>();

  if (phones.isNull() || phones.size() == 0) {
    Serial.println("Campo phones vazio ou inexistente. Mantendo lista local.");
    imprimirLista(lerListaLocal());
    imprimirTempoSincronizacao(inicioSync);
    return false;
  }

  String novaLista = "";

  for (JsonVariant phone : phones) {
    const char* numero = phone.as<const char*>();

    if (numero != nullptr) {
      if (novaLista.length() > 0) {
        novaLista += ",";
      }

      novaLista += numero;
    }
  }

  Serial.println("Lista recebida da API:");
  imprimirLista(novaLista);

  salvarListaLocal(novaLista);

  Serial.println("Lista final salva no ESP32:");
  imprimirLista(lerListaLocal());

  imprimirTempoSincronizacao(inicioSync);

  return true;
}

// ===============================
// TESTE MANUAL DA SINCRONIZACAO
// ===============================

void testarAtualizacaoListaAPI() {
  Serial.println();
  Serial.println("===== TESTE DE SINCRONIZACAO DA LISTA =====");

  Serial.println("Lista local ANTES da API:");
  imprimirLista(lerListaLocal());

  bool sucesso = sincronizarTelefones();

  if (sucesso) {
    Serial.println("Resultado: sincronizacao concluida com sucesso.");
  } else {
    Serial.println("Resultado: sincronizacao falhou. A lista local anterior foi mantida.");
  }

  Serial.println("Lista local DEPOIS da tentativa:");
  imprimirLista(lerListaLocal());

  Serial.println("===== FIM DO TESTE DE SINCRONIZACAO =====");
}

// ===============================
// SMS
// ===============================

int lerQualidadeSinal() {
  String resposta = enviarATComResposta("AT+CSQ", 10000L);
  int pos = resposta.indexOf("+CSQ:");

  if (pos == -1) {
    return -1;
  }

  int doisPontos = resposta.indexOf(':', pos);
  int virgula = resposta.indexOf(',', doisPontos + 1);

  if (doisPontos == -1 || virgula == -1) {
    return -1;
  }

  return resposta.substring(doisPontos + 1, virgula).toInt();
}

bool redeGSMRegistrada() {
  String resposta = enviarATComResposta("AT+CREG?", 10000L);

  return resposta.indexOf(",1") != -1 || resposta.indexOf(",5") != -1;
}

bool simPronto() {
  String resposta = enviarATComResposta("AT+CPIN?", 10000L);
  return resposta.indexOf("READY") != -1;
}

void diagnosticarFalhaSMS(String respostaEnvio) {
  respostaEnvio.trim();

  Serial.println("Falha no envio do SMS.");

  if (respostaEnvio.indexOf("+CMS ERROR") != -1) {
    int pos = respostaEnvio.indexOf("+CMS ERROR");
    Serial.print("Erro SMS informado pelo modem: ");
    Serial.println(respostaEnvio.substring(pos));
  } else if (respostaEnvio.indexOf("+CME ERROR") != -1) {
    int pos = respostaEnvio.indexOf("+CME ERROR");
    Serial.print("Erro do modem: ");
    Serial.println(respostaEnvio.substring(pos));
  } else {
    Serial.println("O modem retornou ERROR generico ou timeout.");
  }

  Serial.println("Diagnostico rapido:");

  Serial.print("SIM card: ");
  Serial.println(simPronto() ? "pronto" : "nao pronto");

  Serial.print("Registro GSM: ");
  Serial.println(redeGSMRegistrada() ? "registrado" : "nao registrado");

  int sinal = lerQualidadeSinal();
  Serial.print("Sinal CSQ: ");
  Serial.println(sinal);

  if (sinal == 99 || sinal < 10) {
    Serial.println("Aviso: sinal fraco ou indisponivel pode impedir SMS.");
  }
}

bool recuperarModemAposFalhaSMS() {
  Serial.println("Recuperando modem SIM800L para nova tentativa de SMS...");

  SerialAT.write(27); // ESC
  delay(500);

  if (!modem.restart()) {
    Serial.println("Aviso: modem.restart() falhou. Tentando seguir com AT basico...");
    enviarATComResposta("AT", 5000L);
  }

  delay(8000);

  if (!conectarRedeGSM()) {
    Serial.println("ERRO: modem nao voltou para a rede GSM apos recuperacao.");
    return false;
  }

  return true;
}

bool prepararSMS() {
  Serial.println("Preparando modem para SMS...");

  enviarATComResposta("AT+CMEE=2", 10000L);

  if (!simPronto()) {
    Serial.println("ERRO: SIM card nao esta pronto.");
    return false;
  }

  if (!redeGSMRegistrada()) {
    Serial.println("ERRO: modem nao esta registrado na rede GSM para SMS.");
    return false;
  }

  int sinal = lerQualidadeSinal();

  if (sinal == 99 || sinal < 10) {
    Serial.print("Aviso: sinal baixo para SMS. CSQ = ");
    Serial.println(sinal);
  }

  if (!enviarATOK("AT+CMGF=1", 10000L)) {
    Serial.println("ERRO: nao conseguiu colocar SMS em modo texto.");
    return false;
  }

  enviarATComResposta("AT+CSCS=\"GSM\"", 10000L);
  enviarATComResposta("AT+CSMP=17,167,0,0", 10000L);

  return true;
}

bool aguardarPromptSMS(String &resposta) {
  resposta = "";
  unsigned long inicio = millis();

  while (millis() - inicio < 15000UL) {
    while (SerialAT.available()) {
      char c = SerialAT.read();
      resposta += c;
    }

    if (resposta.indexOf(">") != -1) {
      return true;
    }

    if (resposta.indexOf("ERROR") != -1 ||
        resposta.indexOf("+CMS ERROR") != -1 ||
        resposta.indexOf("+CME ERROR") != -1) {
      return false;
    }

    delay(20);
  }

  return false;
}

bool aguardarConfirmacaoSMS(String &resposta) {
  resposta = "";
  unsigned long inicio = millis();

  while (millis() - inicio < 60000UL) {
    while (SerialAT.available()) {
      char c = SerialAT.read();
      resposta += c;
    }

    if (resposta.indexOf("+CMGS:") != -1 && resposta.indexOf("OK") != -1) {
      return true;
    }

    if (resposta.indexOf("ERROR") != -1 ||
        resposta.indexOf("+CMS ERROR") != -1 ||
        resposta.indexOf("+CME ERROR") != -1) {
      return false;
    }

    delay(50);
  }

  return false;
}

bool enviarSMSParaNumero(String numero, String mensagem) {
  numero.trim();
  mensagem.trim();

  if (numero.length() == 0) {
    Serial.println("Numero vazio. SMS cancelado.");
    return false;
  }

  if (mensagem.length() == 0) {
    Serial.println("Mensagem vazia. SMS cancelado.");
    return false;
  }

  Serial.print("Enviando SMS para ");
  Serial.println(numero);

  if (!prepararSMS()) {
    return false;
  }

  for (int tentativa = 1; tentativa <= 2; tentativa++) {
    Serial.print("Tentativa SMS ");
    Serial.print(tentativa);
    Serial.println(" de 2...");

    limparSerialAT();

    SerialAT.print("AT+CMGS=\"");
    SerialAT.print(numero);
    SerialAT.println("\"");

    String resposta = "";
    bool falhou = false;

    if (!aguardarPromptSMS(resposta)) {
      Serial.println("ERRO: modem nao liberou o prompt > para escrever SMS.");
      diagnosticarFalhaSMS(resposta);
      falhou = true;
    } else {
      SerialAT.print(mensagem);
      SerialAT.write(26); // CTRL+Z envia SMS

      if (aguardarConfirmacaoSMS(resposta)) {
        Serial.println("SMS enviado com sucesso.");

        if (DEBUG_AT) {
          Serial.println(resposta);
        }

        return true;
      }

      diagnosticarFalhaSMS(resposta);
      falhou = true;
    }

    if (falhou && tentativa == 1) {
      Serial.println("Primeira tentativa de SMS falhou. Reiniciando apenas o modem SIM800L...");

      if (!recuperarModemAposFalhaSMS()) {
        Serial.println("Nao foi possivel recuperar o modem para segunda tentativa.");
        return false;
      }

      if (!prepararSMS()) {
        Serial.println("Nao foi possivel preparar SMS apos recuperacao do modem.");
        return false;
      }
    }

    delay(5000);
  }

  Serial.println("SMS nao enviado apos 2 tentativas.");
  return false;
}

void enviarMensagemParaListaLocal(String mensagem) {
  Serial.println();
  Serial.println("Enviando mensagem para todos os numeros da lista local...");

  String lista = lerListaLocal();

  int inicio = 0;
  int enviados = 0;
  int falhas = 0;

  while (true) {
    int fim = lista.indexOf(',', inicio);
    String numero;

    if (fim == -1) {
      numero = lista.substring(inicio);
    } else {
      numero = lista.substring(inicio, fim);
    }

    numero.trim();

    if (numero.length() > 0) {
      if (enviarSMSParaNumero(numero, mensagem)) {
        enviados++;
      } else {
        falhas++;
      }

      delay(5000);
    }

    if (fim == -1) {
      break;
    }

    inicio = fim + 1;
  }

  Serial.print("SMS enviados: ");
  Serial.println(enviados);

  Serial.print("Falhas no envio: ");
  Serial.println(falhas);
}

void enviarSMSTesteParaListaLocal() {
  String mensagem = "Teste do sistema aviario: SMS enviado pelo ESP32 SIM800L.";
  enviarMensagemParaListaLocal(mensagem);
}

void enviarAlertaTemperaturaParaLista(float temperatura, float umidade) {
  String mensagem = "ALERTA AVIARIO: temperatura alta detectada. Temp: ";
  mensagem += String(temperatura, 2);
  mensagem += " C";

  if (!isnan(umidade)) {
    mensagem += " | Umidade: ";
    mensagem += String(umidade, 1);
    mensagem += "%";
  }

  mensagem += ". Verifique o ambiente.";

  enviarMensagemParaListaLocal(mensagem);
}

// ===============================
// DHT11
// ===============================

bool lerDHT11(float &temperatura, float &umidade) {
  temperatura = NAN;
  umidade = NAN;

  if (!SENSOR_DHT_ATIVO) {
    Serial.println("DHT11 desativado no codigo. Quando o sensor chegar, altere SENSOR_DHT_ATIVO para true.");
    return false;
  }

  float leituraUmidade = dht.readHumidity();
  float leituraTemperatura = dht.readTemperature();

  if (isnan(leituraTemperatura) || isnan(leituraUmidade)) {
    Serial.println("ERRO: falha ao ler DHT11.");
    Serial.println("Verifique VCC, GND, pino DATA e resistor de pull-up se necessario.");
    return false;
  }

  temperatura = leituraTemperatura;
  umidade = leituraUmidade;

  return true;
}

void imprimirLeituraDHT11(float temperatura, float umidade) {
  Serial.print("DHT11 | Temperatura: ");
  Serial.print(temperatura, 2);
  Serial.print(" C | Umidade: ");
  Serial.print(umidade, 1);
  Serial.println(" %");
}

void mostrarTemperaturaAtual() {
  float temperatura;
  float umidade;

  if (!lerDHT11(temperatura, umidade)) {
    return;
  }

  imprimirLeituraDHT11(temperatura, umidade);
}

// ===============================
// ALERTA DE TEMPERATURA
// ===============================

void verificarTemperaturaEEnviarAlerta(float temperaturaAtual, float umidadeAtual) {
  if (temperaturaAtual >= LIMITE_TEMPERATURA_C) {
    bool podeEnviar = false;

    if (!alertaTemperaturaAtivo) {
      podeEnviar = true;
    }

    if (millis() - ultimoAlertaTemperatura >= INTERVALO_REENVIO_ALERTA) {
      podeEnviar = true;
    }

    if (podeEnviar) {
      Serial.println("Temperatura atingiu ou passou do limite.");
      Serial.println("Atualizando lista pela API antes de enviar o alerta...");

      bool listaAtualizada = sincronizarTelefones();

      if (listaAtualizada) {
        Serial.println("Lista sincronizada com sucesso. Enviando SMS para a lista atualizada...");
      } else {
        Serial.println("Nao foi possivel sincronizar agora. Enviando SMS para a ultima lista local salva...");
      }

      enviarAlertaTemperaturaParaLista(temperaturaAtual, umidadeAtual);

      alertaTemperaturaAtivo = true;
      ultimoAlertaTemperatura = millis();
    }
  }

  if (temperaturaAtual <= (LIMITE_TEMPERATURA_C - HISTERESE_TEMPERATURA_C)) {
    if (alertaTemperaturaAtivo) {
      Serial.println("Temperatura voltou abaixo da faixa de alerta. Sistema liberado para novo alerta futuro.");
    }

    alertaTemperaturaAtivo = false;
  }
}

void simularAlertaTemperatura() {
  float temperaturaSimulada = LIMITE_TEMPERATURA_C + 2.5;

  Serial.println();
  Serial.println("Simulando alerta de temperatura alta...");
  verificarTemperaturaEEnviarAlerta(temperaturaSimulada, 0.0);
}

// ===============================
// SETUP
// ===============================

void setup() {
  Serial.begin(115200);
  delay(3000);

  Serial.println();
  Serial.println("Iniciando ESP32 + SIM800L - Sistema Aviario");
  Serial.println("Modo: Wi-FiManager para API + SIM800L para SMS");

  if (SENSOR_DHT_ATIVO) {
    Serial.println("Inicializando sensor DHT11...");
    dht.begin();
    delay(2000);
  } else {
    Serial.println("DHT11 desativado temporariamente.");
  }

  Serial.println("Lista carregada da memoria flash:");
  imprimirLista(lerListaLocal());

  ligarModem();

  SerialAT.begin(115200, SERIAL_8N1, MODEM_RX, MODEM_TX);
  delay(8000);

  if (!inicializarModem()) {
    Serial.println("ERRO: sistema iniciado sem modem.");
  } else {
    String info = modem.getModemInfo();
    Serial.print("Modem: ");
    Serial.println(info);

    if (!conectarRedeGSM()) {
      Serial.println("Nao foi possivel conectar na rede GSM.");
      Serial.println("SMS pode nao funcionar ate registrar na rede.");
    }
  }

  if (SINCRONIZAR_API_NO_SETUP) {
    sincronizarTelefones();
  } else {
    Serial.println("Sincronizacao automatica no inicio esta desativada.");
  }

  ultimaSincronizacao = millis();

  Serial.println();
  Serial.println("Sistema pronto.");
  Serial.print("Sincronizacao periodica automatica a cada ");
  Serial.print(INTERVALO_SYNC / 1000UL);
  Serial.println(" segundos.");
  Serial.println("Exibicao automatica de temperatura no serial desativada.");
  mostrarMenu();
}

// ===============================
// LOOP
// ===============================

void loop() {
  if (Serial.available()) {
    char comando = Serial.read();

    if (comando == '\n' || comando == '\r') {
      return;
    }

    bool comandoReconhecido = true;

    if (comando == 'a' || comando == 'A') {
      testarAtualizacaoListaAPI();
      ultimaSincronizacao = millis();
    } else if (comando == 'l' || comando == 'L') {
      imprimirLista(lerListaLocal());
    } else if (comando == 's' || comando == 'S') {
      enviarSMSTesteParaListaLocal();
    } else if (comando == 't' || comando == 'T') {
      mostrarTemperaturaAtual();
    } else if (comando == 'e' || comando == 'E') {
      simularAlertaTemperatura();
    } else if (comando == 'w' || comando == 'W') {
      resetarWiFiSalvo();
    } else {
      comandoReconhecido = false;
      Serial.println();
      Serial.println("Comando invalido.");
    }

    while (Serial.available()) {
      Serial.read();
    }

    if (comandoReconhecido) {
      Serial.println();
      Serial.println("Operacao finalizada.");
    }

    mostrarMenu();
  }

  if (SINCRONIZAR_API_PERIODICAMENTE && millis() - ultimaSincronizacao >= INTERVALO_SYNC) {
    contadorSincronizacaoPeriodica++;

    Serial.println();
    Serial.println("===== SINCRONIZACAO PERIODICA AUTOMATICA =====");
    Serial.print("Ciclo periodico: ");
    Serial.println(contadorSincronizacaoPeriodica);
    Serial.print("Intervalo configurado: ");
    Serial.print(INTERVALO_SYNC / 1000UL);
    Serial.println(" segundos");

    bool sucessoSync = sincronizarTelefones();

    Serial.print("Resultado da sincronizacao periodica: ");
    Serial.println(sucessoSync ? "sucesso" : "falha - lista local mantida");

    Serial.println("===== FIM DA SINCRONIZACAO PERIODICA =====");

    ultimaSincronizacao = millis();
  }

  if (SENSOR_DHT_ATIVO && millis() - ultimaLeituraTemperatura >= INTERVALO_LEITURA_TEMPERATURA) {
    ultimaLeituraTemperatura = millis();

    float temperaturaAtual;
    float umidadeAtual;

    if (lerDHT11(temperaturaAtual, umidadeAtual)) {
      if (MOSTRAR_TEMPERATURA_AUTOMATICA) {
        imprimirLeituraDHT11(temperaturaAtual, umidadeAtual);
      }

      verificarTemperaturaEEnviarAlerta(temperaturaAtual, umidadeAtual);
    }
  }
}