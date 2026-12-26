#include <atomic>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>
#include "mqtt_client.hpp"
#include "nlohmann/json.hpp"
#include "storage.hpp"

void check(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void receive_bytes(int socket, unsigned char* bytes, std::size_t size)
{
    const auto received = recv(socket, bytes, size, MSG_WAITALL);
    check(received == static_cast<ssize_t>(size), "Incomplete MQTT packet");
}

std::vector<unsigned char> receive_packet(int socket, unsigned char& header)
{
    receive_bytes(socket, &header, 1);

    // MQTT encodes the remaining packet length in up to four bytes.
    std::size_t size = 0;
    std::size_t multiplier = 1;
    for (int i = 0; i < 4; ++i)
    {
        unsigned char byte = 0;
        receive_bytes(socket, &byte, 1);
        size += (byte & 0x7f) * multiplier;
        if ((byte & 0x80) == 0)
        {
            std::vector<unsigned char> payload(size);
            receive_bytes(socket, payload.data(), payload.size());
            return payload;
        }
        multiplier *= 128;
    }

    check(false, "Invalid MQTT packet length");
    return {};
}

void send_packet(int socket, std::initializer_list<unsigned char> bytes)
{
    const auto sent = send(socket, bytes.begin(), bytes.size(), MSG_NOSIGNAL);
    check(sent == static_cast<ssize_t>(bytes.size()), "Failed to send MQTT response");
}

int accept_connection(int listener, mosquitto* client)
{
    const int peer = accept(listener, nullptr, nullptr);
    check(peer >= 0, "Failed to accept MQTT connection");

    unsigned char header = 0;
    receive_packet(peer, header);
    check(header == 0x10, "Expected MQTT CONNECT");
    send_packet(peer, {0x20, 0x02, 0x00, 0x00}); // Successful MQTT 3.1.1 CONNACK.
    check(mosquitto_loop(client, 1000, 1) == MOSQ_ERR_SUCCESS, "Failed to process CONNACK");
    return peer;
}

struct Publication
{
    unsigned char header;
    int mid;
    std::string payload;
};

Publication receive_publish(int socket, const std::string& expected_topic)
{
    unsigned char header = 0;
    const auto packet = receive_packet(socket, header);
    check(header == 0x32 || header == 0x3a, "Expected a QoS 1 MQTT PUBLISH");
    check(packet.size() >= 4, "Missing MQTT topic length or message ID");

    const std::size_t topic_length = (packet[0] << 8) | packet[1];
    const std::size_t mid_offset = 2 + topic_length;
    check(packet.size() >= mid_offset + 2, "Missing MQTT topic or message ID");
    check(std::string(packet.begin() + 2, packet.begin() + mid_offset) == expected_topic,
          "Unexpected MQTT topic or extra publication");

    const int mid = (packet[mid_offset] << 8) | packet[mid_offset + 1];
    return {header, mid, std::string(packet.begin() + mid_offset + 2, packet.end())};
}

void acknowledge_publish(int socket, mosquitto* client, int mid)
{
    send_packet(socket, {0x40, 0x02, static_cast<unsigned char>(mid >> 8), static_cast<unsigned char>(mid)});
    check(mosquitto_loop(client, 1000, 1) == MOSQ_ERR_SUCCESS, "Failed to process PUBACK");
}

void test_telemetry_puback_after_reconnect()
{
    // Use an in-memory database and an ephemeral loopback port for this test.
    init_storage(":memory:");
    check(save_telemetry_csv(4, 1000, "rpm", 800.0, 10), "Failed to insert RPM");
    check(save_telemetry_csv(7, 2000, "speed", 0.0, 10), "Failed to insert speed");
    check(save_telemetry_csv(9, 3000, "coolantTemp", 70.0, 10), "Failed to insert coolant temperature");

    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    check(listener >= 0, "Failed to create the test listener");
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    check(bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0, "Failed to bind loopback");
    check(listen(listener, 1) == 0, "Failed to listen for MQTT connections");
    socklen_t address_size = sizeof(address);
    check(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &address_size) == 0, "Missing test port");

    std::atomic<bool> connected{false};
    mosquitto* client = mosquitto_new("telemetry-ack-test", true, &connected);
    check(client != nullptr, "Failed to create the MQTT client");
    check(mosquitto_int_option(client, MOSQ_OPT_PROTOCOL_VERSION, MQTT_PROTOCOL_V311) == MOSQ_ERR_SUCCESS,
          "Failed to select MQTT 3.1.1");
    mosquitto_connect_callback_set(client, on_connect);
    mosquitto_disconnect_callback_set(client, on_disconnect);
    mosquitto_publish_callback_set(client, on_publish);
    check(mosquitto_connect(client, "127.0.0.1", ntohs(address.sin_port), 60) == MOSQ_ERR_SUCCESS,
          "Failed to connect to the test listener");
    int peer = accept_connection(listener, client);
    check(connected, "Connection callback did not mark the client as connected");

    send_alert_telemetry(client, 100.0, "HIGH_SPEED", 95.0, 1000);
    const auto alert = receive_publish(peer, "vehicle/alerts/critical");
    send_telemetry(client, 2);
    const auto first = receive_publish(peer, "vehicle/telemetry");
    const auto records = nlohmann::json::parse(first.payload);
    check(records.size() == 2 && records.at(0).at("id") == 4 && records.at(1).at("id") == 7,
          "Unexpected records in the first telemetry batch");
    check(records.at(0).at("timestamp") == 1000 && records.at(0).at("metric") == "rpm"
          && records.at(0).at("value") == 800.0, "Unexpected RPM reading");
    check(records.at(1).at("timestamp") == 2000 && records.at(1).at("metric") == "speed"
          && records.at(1).at("value") == 0.0, "Zero speed was not preserved in the payload");
    check(count_csv_records() == 3, "Telemetry was deleted before PUBACK");

    // The alert PUBACK must leave telemetry pending, even on the next send attempt.
    acknowledge_publish(peer, client, alert.mid);
    send_telemetry(client, 2);
    check(count_csv_records() == 3, "Alert PUBACK deleted telemetry");

    // Drop the connection after receiving the batch and before sending its PUBACK.
    close(peer);
    check(mosquitto_loop(client, 1000, 1) == MOSQ_ERR_CONN_LOST, "Client did not detect the dropped connection");
    check(!connected && count_csv_records() == 3, "The unacknowledged batch did not survive disconnection");

    check(mosquitto_reconnect(client) == MOSQ_ERR_SUCCESS, "Failed to reconnect the MQTT client");
    peer = accept_connection(listener, client);
    check(connected, "Connection callback did not mark the client as reconnected");
    const auto repeated = receive_publish(peer, "vehicle/telemetry");
    check(repeated.header == 0x3a && repeated.mid == first.mid && repeated.payload == first.payload,
          "The pending QoS 1 batch was not retransmitted after reconnecting");
    check(count_csv_records() == 3, "Retransmission deleted telemetry before PUBACK");

    acknowledge_publish(peer, client, repeated.mid);
    const auto remaining = get_data_to_publish(10);
    check(remaining.data.size() == 1 && remaining.data.front().id == 9,
          "PUBACK did not delete exactly the confirmed batch");

    send_telemetry(client, 2);
    const auto next = receive_publish(peer, "vehicle/telemetry");
    const auto next_records = nlohmann::json::parse(next.payload);
    check(next_records.size() == 1 && next_records.at(0).at("id") == 9,
          "A second telemetry publication was queued before the first PUBACK");
    check(next_records.at(0).at("timestamp") == 3000 && next_records.at(0).at("metric") == "coolantTemp"
          && next_records.at(0).at("value") == 70.0, "Unexpected coolant temperature reading");
    acknowledge_publish(peer, client, next.mid);
    check(count_csv_records() == 0, "The next batch was not cleared after PUBACK");

    mosquitto_destroy(client);
    close(peer);
    close(listener);
    close_storage();
}

int main()
{
    check(mosquitto_lib_init() == MOSQ_ERR_SUCCESS, "Failed to initialize libmosquitto");
    test_telemetry_puback_after_reconnect();
    mosquitto_lib_cleanup();
    return 0;
}
