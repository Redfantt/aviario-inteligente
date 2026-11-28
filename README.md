# Aviário Inteligente

Sistema IoT para monitoramento de temperatura e umidade em aviários, com sincronização de destinatários por Wi-Fi e alertas por SMS via rede GSM. Projeto acadêmico de Sistemas de Informação.

> **Estado do código:** este repositório contém a API Python recuperada e uma versão de backup do firmware. O dispositivo previamente gravado foi observado em funcionamento, mas a equivalência entre o firmware gravado e este código-fonte ainda não foi confirmada. O backup usa alerta de temperatura alta a partir de 31,90 °C, histerese de 0,50 °C e não implementa um alerta específico de temperatura baixa. Não o confunda com a versão final do TCC antes de reconciliar as versões.

## Arquitetura

```mermaid
flowchart LR
    DHT[DHT11] --> ESP[ESP32]
    ESP <-->|Wi-Fi / HTTP REST| API[API Flask / AlwaysData]
    API <-->|Leitura e escrita| DB[(Cloud Firestore)]
    ESP --> GSM[SIM800L]
    GSM -->|SMS| U[Destinatário]
    ESP --> FLASH[Memória flash / Preferences]
```

O ESP32 lê o sensor, consulta a lista de telefones e mantém a última lista válida em memória não volátil. O modem SIM800L envia SMS. A API pode ser hospedada remotamente, permitindo que o dispositivo funcione sem o servidor local. Este backup não implementa acionamento físico de refrigeração.

## Estrutura

```text
aviario-inteligente/
├── README.md
├── .gitignore
├── api-aviario/
│   ├── app.py
│   └── requirements.txt
└── firmware-aviario/
    ├── platformio.ini
    ├── include/
    │   └── config.example.h
    └── src/
        └── main.cpp
```

## Hardware e ferramentas

- ESP32 (configuração de build `esp32dev`; o código indica pinagem LilyGO/TTGO T-Call; confirme a revisão da placa).
- Sensor DHT11 (DATA no GPIO 13, conforme o backup).
- Modem SIM800L, SIM com suporte a SMS e cobertura GSM 2G.
- Alimentação adequada à placa e ao modem, cabo USB de dados.
- [Visual Studio Code](https://code.visualstudio.com/), [PlatformIO IDE](https://marketplace.visualstudio.com/items?itemName=platformio.platformio-ide), [Git](https://git-scm.com/downloads), [Python](https://www.python.org/downloads/) (3.12 recomendado).
- Projeto Firebase com Cloud Firestore e credencial de conta de serviço autorizada.

No computador testado, o conversor USB CH9102 foi reconhecido como COM3. A porta pode variar. Se necessário, verifique o driver USB e o Gerenciador de Dispositivos.

## 1. Clonar o repositório

Na página do repositório no GitHub, clique em **Code** e copie o endereço HTTPS. No terminal:

```bash
git clone URL_DO_REPOSITORIO
cd aviario-inteligente
```

Substitua `URL_DO_REPOSITORIO` pelo link real após a publicação.

## 2. Executar a API localmente (Windows, CMD)

```cmd
cd api-aviario
python -m venv .venv
.venv\Scripts\activate.bat
python -m pip install -r requirements.txt
```

As dependências declaradas são Flask, Flask-CORS, Firebase Admin e Gunicorn (servidor destinado ao ambiente de hospedagem Unix/Linux). Para execução local no Windows, use Flask.

No Firebase Console, configure o Firestore e obtenha uma chave de conta de serviço autorizada. Salve a chave como `api-aviario/firebase-key.json`. Alternativamente, configure a variável de ambiente `FIREBASE_KEY_JSON` com o conteúdo JSON da credencial, por mecanismo seguro. Nunca inclua essa chave no Git.

A coleção utilizada é `devices`. Crie, no seu ambiente de teste, um documento `aviario_01` com o campo `phones` do tipo array de strings. Utilize apenas números autorizados para receber SMS.

```cmd
python -m flask --app app run --host 127.0.0.1 --port 5000
```

Acesse `http://127.0.0.1:5000/` para verificar o serviço. Para consultar a lista, acesse `http://127.0.0.1:5000/api/devices/aviario_01/phones`.

Resposta ilustrativa:

```json
{"device_id":"aviario_01","phones":["+55DDDNUMERO"]}
```

O servidor local deve permanecer aberto durante os testes. O endereço 127.0.0.1 só é acessível no próprio computador; não é um endereço de API para o ESP32. Para uso real, configure uma API remota protegida ou um ambiente de testes de rede controlado.

## 3. Endpoints REST

| Método | Rota | Operação / corpo JSON |
| --- | --- | --- |
| GET | `/` | Estado do serviço |
| GET | `/api/devices/{device_id}/phones` | Consulta telefones |
| POST | `/api/devices/{device_id}/phones` | Cadastra: `{"phone":"+55DDDNUMERO"}` |
| PUT | `/api/devices/{device_id}/phones` | Atualiza: `{"old_phone":"...","new_phone":"..."}` |
| DELETE | `/api/devices/{device_id}/phones` | Remove: `{"phone":"+55DDDNUMERO"}` |

Use POST, PUT e DELETE apenas com uma base de teste ou autorização expressa: alteram os dados no Firestore, inclusive se a API local utilizar a mesma credencial de produção.

## 4. Configurar o firmware

1. No VS Code, instale PlatformIO IDE.
2. Abra a pasta `firmware-aviario` (a que contém `platformio.ini`).
3. Copie `include/config.example.h` para `include/config.h` (no CMD dentro de `firmware-aviario`: `copy include\config.example.h include\config.h`).
4. Edite o `config.h` com a URL completa do endpoint autorizado, um telefone de teste autorizado e uma senha de portal Wi-Fi própria. O código usa `HTTPClient` como no backup; o suporte a HTTPS com validação de certificado precisa ser implementado/verificado antes de operar com uma URL HTTPS. Não envie credenciais por HTTP público.
5. Em PlatformIO > Project Tasks > esp32dev > General, clique em **Build**. O PlatformIO instala as dependências declaradas automaticamente.
6. Se necessário, configure `monitor_port` e `upload_port` no `platformio.ini` para a porta reconhecida (por exemplo, COM3). Sem esses campos, o PlatformIO tenta detectar a porta.

### Bibliotecas C++

| Biblioteca | Uso |
| --- | --- |
| TinyGSM | Comunicação com o SIM800L |
| WiFiManager | Portal de configuração Wi-Fi |
| ArduinoJson 7 | Leitura da resposta JSON da API |
| DHT sensor library | Leitura do DHT11 |
| Adafruit Unified Sensor | Dependência do driver de sensor |
| Arduino, WiFi, HTTPClient e Preferences | Componentes do framework ESP32 Arduino |

### Compilar, monitorar e gravar

- **Build:** compila sem sobrescrever a placa.
- **Monitor:** abre a porta serial a 115200 baud; não compila nem grava. Se um firmware já estiver na placa, pode ser monitorado diretamente.
- **Upload:** grava uma nova versão do firmware. Use apenas após confirmar o código e a placa corretos e preservar a versão funcional. Não é necessário para a demonstração do dispositivo já gravado.

Na primeira conexão Wi-Fi, o backup cria a rede `Aviario-Config` e o portal pode ser acessado em `http://192.168.4.1`. Use a senha definida no arquivo local `config.h`.

### Comandos do monitor serial (backup)

| Comando | Ação |
| --- | --- |
| `a` | Sincronizar telefones com a API |
| `l` | Listar telefones locais |
| `t` | Mostrar temperatura e umidade |
| `s` | Enviar SMS de teste (envio real) |
| `e` | Simular alerta de temperatura alta (pode enviar SMS real) |
| `w` | Apagar Wi-Fi salvo e reiniciar a configuração |

## 5. Testes observados e pendências

No dispositivo previamente gravado, foram observados: leituras de temperatura e umidade, envio de SMS reportado como bem-sucedido, sincronização da API remota com HTTP 200 e retorno da lista de telefones. Também foi observada a rota raiz da API local respondendo HTTP 200. A consulta do Firestore pela API local ainda deve ser confirmada. Esses resultados não substituem a validação do código publicado nesta pasta.

## 6. Segurança e publicação

- O arquivo de credenciais Firebase e `config.h` não devem ser publicados. O `.gitignore` já os exclui.
- A API recuperada não implementa autenticação/autorização nas rotas de telefones e usa CORS aberto. Mantenha o repositório privado inicialmente. Proteja a API implantada com autenticação/autorização, validação de entradas e HTTPS antes de disponibilizá-la publicamente; um repositório privado por si só não protege o endpoint online.
- Não publique números de telefone reais, senhas, URLs de endpoints desprotegidos ou logs com dados pessoais.
- Se uma credencial foi anteriormente publicada ou incluída em histórico Git compartilhado, revogue-a e gere outra. Não importe um histórico Git antigo sem auditoria.
- Este repositório não define licença de código; escolha uma licença se desejar autorizar reutilização pública.

## Autoria

Projeto desenvolvido no contexto do Trabalho de Conclusão de Curso em Sistemas de Informação. A referência acadêmica pode incluir o endereço definitivo deste repositório após sua publicação.
