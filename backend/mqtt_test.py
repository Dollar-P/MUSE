import ssl
from getpass import getpass
import paho.mqtt.client as mqtt

BROKER = "mqtt.netpie.io"
PORT = 1883
TOPIC = "@msg/muse/test"

CLIENT_ID = input("Backend Client ID: ").strip()
TOKEN = getpass("Backend Token: ").strip()


def on_connect(client, userdata, flags, reason_code, properties):
    print(f"Connection result: {reason_code}")

    if reason_code == 0:
        print("Connected to NETPIE!")
        client.subscribe(TOPIC, qos=1)


def on_subscribe(client, userdata, mid, reason_codes, properties):
    print(f"Subscription result: {reason_codes}")

    if all(not code.is_failure for code in reason_codes):
        print(f"Listening on {TOPIC}")
    else:
        print("Subscription failed")


def on_message(client, userdata, msg):
    print(f"Topic: {msg.topic}")
    print(f"Message: {msg.payload.decode('utf-8', errors='replace')}")
    print("-" * 40)


client = mqtt.Client(
    mqtt.CallbackAPIVersion.VERSION2,
    client_id=CLIENT_ID,
    protocol=mqtt.MQTTv311
)

client.username_pw_set(TOKEN)
# client.tls_set(cert_reqs=ssl.CERT_REQUIRED)

client.on_connect = on_connect
client.on_subscribe = on_subscribe
client.on_message = on_message

client.connect(BROKER, PORT, 60)
client.loop_forever()