import paho.mqtt.client as mqtt
import json
from rich.progress_bar import ProgressBar
from rich.live import Live
from rich.table import Table

ALERT_METRICS = {
    "HIGH_RPM": "rpm",
    "OVERSPEED": "speed",
    "ENGINE_OVERHEAT": "coolantTemp",
}


def visualInfo(records, userdata):
    updated = {}

    for record in records:
        rpm = record["rpm"]
        speed = record["speed"]
        coolantTemp = record["coolantTemp"]

        if rpm is not None and rpm != 0:
            updated["rpm"] = record
        if speed is not None and rpm == 0 and coolantTemp == 0:
            updated["speed"] = record
        if coolantTemp is not None and coolantTemp != 0:
            updated["coolantTemp"] = record

    for metric, record in updated.items():
        userdata["latest"][metric] = record[metric]

    alert = userdata["alert"]
    if alert is not None:
        metric = ALERT_METRICS.get(alert["alert"])
        reading = updated.get(metric)
        if (
            reading is not None
            and reading.get("timestamp", 0) >= alert.get("timestamp", 0)
            and reading[metric] <= alert["threshold"]
        ):
            userdata["alert"] = None


def render_dashboard(userdata):
    latest = userdata["latest"]
    userdata["display"].update(
        build_dashboard(latest["rpm"], latest["speed"], latest["coolantTemp"], userdata["alert"]),
        refresh=True,
    )


def build_dashboard(rpm, speed, coolantTemp, alert):
    panel = Table.grid(padding=(2, 2))
    panel.add_column(width=12)
    panel.add_column(width=30)
    panel.add_column(width=12, justify="right")

    metrics = [
        ("RPM", rpm, 4500, "rpm"),
        ("Speed", speed, 140, "km/h"),
        ("Coolant", coolantTemp, 120, "°C"),
    ]

    for label, value, maximum, unit in metrics:
        if value is None:
            panel.add_row(label, "", "--")
        else:
            bar = ProgressBar(total=maximum, completed=value, width=30)
            panel.add_row(label, bar, f"{value:.1f} {unit}")

    if alert is not None:
        panel.add_row(
            "[bold red]▲ WARNING[/bold red]",
            alert["alert"],
            f'{alert["value"]:g} > {alert["threshold"]:g}',
        )

    return panel

def on_connect(client, userdata, flags, reason_ode, properties):
    if reason_ode == 0:
        client.subscribe("vehicle/telemetry", qos = 1)
        client.subscribe("vehicle/alerts/critical", qos = 1)
        print("Connected to the broker on \"vehicle/telemetry\" and \"vehicle/alerts/critical\" topics.")
    else:
        print(f"An error occurred when connecting to the broker: {reason_ode}")

def on_message(client, userdata, message):
    payload = message.payload.decode("utf-8")
    data = json.loads(payload)

    if message.topic == "vehicle/telemetry":
        visualInfo(data, userdata)
    elif message.topic == "vehicle/alerts/critical":
        userdata["alert"] = data
    else:
        return

    render_dashboard(userdata)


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
        "alert": None,
    })
    client.connect("127.0.0.1", 1883)
    client.loop_forever()

