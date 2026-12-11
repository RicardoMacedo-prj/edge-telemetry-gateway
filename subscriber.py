import paho.mqtt.client as mqtt
import json
from rich.progress_bar import ProgressBar
from rich.live import Live
from rich.table import Table



def visualInfo(records, userdata):
    for record in records:
        rpm = record["rpm"]
        speed = record["speed"]
        coolantTemp = record["coolantTemp"]
        
        if rpm is not None and rpm != 0:
            userdata["latest"]["rpm"] = rpm
        if speed is not None and rpm == 0 and coolantTemp == 0:
            userdata["latest"]["speed"] = speed
        if coolantTemp is not None and coolantTemp != 0:
            userdata["latest"]["coolantTemp"] = coolantTemp
    
    display.update(
        build_dashboard(userdata["latest"]["rpm"], 
                        userdata["latest"]["speed"], 
                        userdata["latest"]["coolantTemp"]),
        refresh=True,
    )


def build_dashboard(rpm, speed, coolantTemp):
    panel = Table.grid(padding=(2, 2))
    panel.add_column(width=12)
    panel.add_column(width=30)
    panel.add_column(width=12, justify="right")

    metrics = [
        ("RPM", rpm, 5000, "rpm"),
        ("Speed", speed, 160, "km/h"),
        ("Coolant", coolantTemp, 120, "°C"),
    ]

    for label, value, maximum, unit in metrics:
        if value is None:
            panel.add_row(label, "", "--")
        else:
            bar = ProgressBar(total=maximum, completed=value, width=30)
            panel.add_row(label, bar, f"{value:.1f} {unit}")

    return panel

def on_connect(client, userdata, flags, reason_ode, properties):
    if reason_ode == 0:
        client.subscribe("vehicle/telemetry", qos = 1)
        print("Connected to the broker on \"vehicle/telemetry\" topic.")
    else:
        print(f"An error occurred when connecting to the broker: {reason_ode}")

def on_message(client, userdata, message):
    payload = message.payload.decode("utf-8")

    records = json.loads(payload)
    visualInfo(records, userdata)

    

client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
client.on_connect = on_connect
client.on_message = on_message

with Live("Waiting for telemetry....", auto_refresh=False) as display:
    client.user_data_set({
        "display": display,
        "latest": {
            "rpm": None,
            "speed": None,
            "coolantTemp": None,
        },
    })
    client.connect("127.0.0.1", 1883)
    client.loop_forever()

