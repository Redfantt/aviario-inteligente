from flask import Flask, jsonify, request
from flask_cors import CORS
import os
import json
import firebase_admin
from firebase_admin import credentials, firestore

app = Flask(__name__)
CORS(app)

# No Render, usa a variável de ambiente FIREBASE_KEY_JSON.
# No computador local, usa o arquivo firebase-key.json.
firebase_key_json = os.getenv("FIREBASE_KEY_JSON")

if firebase_key_json:
    firebase_key_dict = json.loads(firebase_key_json)
    cred = credentials.Certificate(firebase_key_dict)
else:
    cred = credentials.Certificate("firebase-key.json")

firebase_admin.initialize_app(cred)

db = firestore.client()


@app.route("/")
def home():
    return jsonify({
        "status": "API do Aviario Inteligente funcionando"
    })


@app.route("/api/devices/<device_id>/phones", methods=["GET"])
def get_phones(device_id):
    doc_ref = db.collection("devices").document(device_id)
    doc = doc_ref.get()

    if not doc.exists:
        return jsonify({
            "device_id": device_id,
            "phones": []
        }), 404

    data = doc.to_dict()
    phones = data.get("phones", [])

    return jsonify({
        "device_id": device_id,
        "phones": phones
    })


@app.route("/api/devices/<device_id>/phones", methods=["POST"])
def add_phone(device_id):
    body = request.get_json()

    if not body or "phone" not in body:
        return jsonify({
            "erro": "Envie o campo phone"
        }), 400

    phone = body["phone"]

    doc_ref = db.collection("devices").document(device_id)
    doc_ref.set({
        "phones": firestore.ArrayUnion([phone])
    }, merge=True)

    return jsonify({
        "mensagem": "Telefone cadastrado com sucesso",
        "device_id": device_id,
        "phone": phone
    })


@app.route("/api/devices/<device_id>/phones", methods=["PUT"])
def update_phone(device_id):
    body = request.get_json()

    if not body or "old_phone" not in body or "new_phone" not in body:
        return jsonify({
            "erro": "Envie old_phone e new_phone"
        }), 400

    old_phone = body["old_phone"]
    new_phone = body["new_phone"]

    doc_ref = db.collection("devices").document(device_id)
    doc = doc_ref.get()

    if not doc.exists:
        return jsonify({
            "erro": "Dispositivo nao encontrado"
        }), 404

    data = doc.to_dict()
    phones = data.get("phones", [])

    if old_phone not in phones:
        return jsonify({
            "erro": "Telefone antigo nao encontrado"
        }), 404

    phones = [new_phone if p == old_phone else p for p in phones]
    doc_ref.update({
        "phones": phones
    })

    return jsonify({
        "mensagem": "Telefone atualizado com sucesso",
        "device_id": device_id,
        "old_phone": old_phone,
        "new_phone": new_phone
    })


@app.route("/api/devices/<device_id>/phones", methods=["DELETE"])
def delete_phone(device_id):
    body = request.get_json()

    if not body or "phone" not in body:
        return jsonify({
            "erro": "Envie o campo phone"
        }), 400

    phone = body["phone"]

    doc_ref = db.collection("devices").document(device_id)
    doc_ref.update({
        "phones": firestore.ArrayRemove([phone])
    })

    return jsonify({
        "mensagem": "Telefone removido com sucesso",
        "device_id": device_id,
        "phone": phone
    })


if __name__ == "__main__":
    app.run(debug=True)

