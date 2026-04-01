cd ~/ns-3.45/scratch && cat > realistic-qkd-chat.cc << 'ENDOFFILE'
#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/wifi-module.h"
#include "ns3/mobility-module.h"
#include "ns3/applications-module.h"
#include <iomanip>
#include <sstream>
#include <iostream>
#include <vector>
#include <string>
#include <cstdlib>
#include <ctime>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("RealisticQKDChat");

double   g_currentKeyRate        = 5000.0;
double   g_currentBER            = 0.1;
uint32_t g_totalMessagesSent     = 0;
uint32_t g_totalMessagesReceived = 0;
uint32_t g_totalKeysGenerated    = 0;
uint32_t g_keysDiscarded         = 0;
uint32_t g_messagesBlocked       = 0;
uint32_t g_messagesDelayed       = 0;

std::vector<std::string> g_userMessages;
std::vector<bool>        g_eavesdropFlags; // true = this message has eavesdropping

std::string EncryptMessage(const std::string& message, uint8_t key) {
    std::string enc = message;
    for (size_t i = 0; i < enc.length(); i++)
        enc[i] = enc[i] ^ key;
    return enc;
}

std::string DecryptMessage(const std::string& enc, uint8_t key) {
    return EncryptMessage(enc, key);
}

std::string PrintableString(const std::string& str) {
    std::stringstream ss;
    bool hasNonPrintable = false;
    for (char c : str)
        if (!isprint(c)) { hasNonPrintable = true; break; }
    if (hasNonPrintable) {
        ss << "[HEX: ";
        for (size_t i = 0; i < std::min(str.length(), size_t(20)); i++)
            ss << std::hex << std::setw(2) << std::setfill('0')
               << (int)(unsigned char)str[i] << " ";
        if (str.length() > 20) ss << "...";
        ss << "]" << std::dec;
    } else {
        ss << str;
    }
    return ss.str();
}

class QuantumKeyDistributor {
public:
    QuantumKeyDistributor() : m_currentKey(0x5A) {}

    void GenerateQuantumKey() {
        g_totalKeysGenerated++;
        g_currentBER     = 0.1;
        g_currentKeyRate = 5000.0;
        m_currentKey     = static_cast<uint8_t>(rand() % 256);
        std::cout << "\n" << std::string(70, '-') << std::endl;
        std::cout << "QUANTUM KEY DISTRIBUTION (B92 Protocol)" << std::endl;
        std::cout << std::string(70, '-') << std::endl;
        std::cout << "BER      : " << g_currentBER << "% (Secure)" << std::endl;
        std::cout << "Key Rate : " << g_currentKeyRate << " bits/s" << std::endl;
        std::cout << "New Key  : 0x" << std::hex << (int)m_currentKey << std::dec << std::endl;
        std::cout << "Status   : CHANNEL SECURE - SAFE TO TRANSMIT" << std::endl;
        std::cout << std::string(70, '-') << "\n" << std::endl;
    }

    void ReportAttack() {
        g_keysDiscarded++;
        g_currentBER     = 50.0;
        g_currentKeyRate = 0.0;
        std::cout << "\n" << std::string(70, '=') << std::endl;
        std::cout << "WARNING: EAVESDROPPER DETECTED!" << std::endl;
        std::cout << std::string(70, '=') << std::endl;
        std::cout << "BER      : " << g_currentBER << "% - ATTACK IDENTIFIED" << std::endl;
        std::cout << "Key Rate : " << g_currentKeyRate << " bits/s" << std::endl;
        std::cout << "Action   : Key DISCARDED - TRANSMISSION BLOCKED" << std::endl;
        std::cout << std::string(70, '=') << "\n" << std::endl;
    }

    uint8_t GetCurrentKey() const { return m_currentKey; }

private:
    uint8_t m_currentKey;
};

QuantumKeyDistributor g_qkd;

class SecureChatServer : public Application {
public:
    SecureChatServer() : m_socket(0), m_port(9) {}
    virtual ~SecureChatServer() {}
    void Setup(uint16_t port) { m_port = port; }

protected:
    virtual void StartApplication() {
        if (!m_socket) {
            TypeId tid = TypeId::LookupByName("ns3::UdpSocketFactory");
            m_socket = Socket::CreateSocket(GetNode(), tid);
            m_socket->Bind(InetSocketAddress(Ipv4Address::GetAny(), m_port));
        }
        m_socket->SetRecvCallback(MakeCallback(&SecureChatServer::HandleRead, this));
        std::cout << "\n" << std::string(70, '=') << std::endl;
        std::cout << "SECURE CHAT SERVER STARTED" << std::endl;
        std::cout << "Listening on Port : " << m_port << std::endl;
        std::cout << "QKD-Protected Communication Active" << std::endl;
        std::cout << std::string(70, '=') << "\n" << std::endl;
    }

    virtual void StopApplication() {
        if (m_socket) m_socket->Close();
    }

private:
    void HandleRead(Ptr<Socket> socket) {
        Ptr<Packet> packet;
        Address from;
        while ((packet = socket->RecvFrom(from))) {
            if (packet->GetSize() > 0) {
                uint8_t buffer[1024];
                packet->CopyData(buffer, packet->GetSize());
                std::string encMsg((char*)buffer, packet->GetSize());
                std::string decMsg = DecryptMessage(encMsg, g_qkd.GetCurrentKey());
                g_totalMessagesReceived++;
                std::cout << "\nSERVER RECEIVED MESSAGE #" << g_totalMessagesReceived << std::endl;
                std::cout << "Time      : " << Simulator::Now().GetSeconds() << "s" << std::endl;
                std::cout << "Encrypted : " << PrintableString(encMsg) << std::endl;
                std::cout << "Decrypted : " << decMsg << std::endl;
                std::cout << "Key Used  : 0x" << std::hex
                          << (int)g_qkd.GetCurrentKey() << std::dec << "\n" << std::endl;
                Ptr<Packet> reply = Create<Packet>((uint8_t*)encMsg.c_str(), encMsg.size());
                socket->SendTo(reply, 0, from);
            }
        }
    }

    Ptr<Socket> m_socket;
    uint16_t    m_port;
};

class SecureChatClient : public Application {
public:
    SecureChatClient() : m_socket(0), m_serverPort(9),
                         m_messageInterval(Seconds(2.0)),
                         m_messageCount(0), m_maxMessages(0) {}
    virtual ~SecureChatClient() {}

    void Setup(Address serverAddress, uint16_t serverPort,
               Time interval, uint32_t maxMessages) {
        m_serverAddress   = serverAddress;
        m_serverPort      = serverPort;
        m_messageInterval = interval;
        m_maxMessages     = maxMessages;
    }

protected:
    virtual void StartApplication() {
        if (!m_socket) {
            TypeId tid = TypeId::LookupByName("ns3::UdpSocketFactory");
            m_socket = Socket::CreateSocket(GetNode(), tid);
            m_socket->Connect(InetSocketAddress(
                Ipv4Address::ConvertFrom(m_serverAddress), m_serverPort));
        }
        m_socket->SetRecvCallback(MakeCallback(&SecureChatClient::HandleRead, this));
        std::cout << "\n" << std::string(70, '=') << std::endl;
        std::cout << "SECURE CHAT CLIENT STARTED" << std::endl;
        std::cout << "Total Messages : " << m_maxMessages << std::endl;
        std::cout << "Interval       : " << m_messageInterval.GetSeconds() << "s" << std::endl;
        std::cout << std::string(70, '=') << "\n" << std::endl;

        // Schedule first message immediately
        ScheduleMessage(0, Seconds(0.0));
    }

    virtual void StopApplication() {
        if (m_socket) m_socket->Close();
    }

private:
    // Schedule message at index idx to attempt sending after delay dt
    void ScheduleMessage(uint32_t idx, Time dt) {
        Simulator::Schedule(dt, &SecureChatClient::HandleMessage, this, idx);
    }

    // Called when it is time to send message idx
    // If eavesdropped: block for (interval-1)s, then send at the 1s mark
    // If not eavesdropped: send immediately
    void HandleMessage(uint32_t idx) {
        if (idx >= m_maxMessages) return;

        bool hasEavesdrop = g_eavesdropFlags[idx];

        if (hasEavesdrop) {
            // Report attack now
            g_messagesBlocked++;
            g_messagesDelayed++;
            g_qkd.ReportAttack();

            double blockDuration = m_messageInterval.GetSeconds() - 1.0;

            std::cout << std::string(70, '-') << std::endl;
            std::cout << "MESSAGE #" << (idx + 1) << " QUEUED (Eavesdropping Active)" << std::endl;
            std::cout << std::string(70, '-') << std::endl;
            std::cout << "Time    : " << Simulator::Now().GetSeconds() << "s" << std::endl;
            std::cout << "Content : " << g_userMessages[idx] << std::endl;
            std::cout << "Blocked for " << blockDuration
                      << "s — will send when eavesdropping stops." << std::endl;
            std::cout << std::string(70, '-') << "\n" << std::endl;

            // Wait (interval - 1) seconds, then send the message
            Simulator::Schedule(Seconds(blockDuration),
                                &SecureChatClient::SendMessage, this, idx);
        } else {
            // No eavesdropping — send immediately
            SendMessage(idx);
        }

        // Schedule the NEXT message after the full interval
        if (idx + 1 < m_maxMessages) {
            ScheduleMessage(idx + 1, m_messageInterval);
        }
    }

    void SendMessage(uint32_t idx) {
        g_qkd.GenerateQuantumKey();
        std::string message    = g_userMessages[idx];
        uint8_t     key        = g_qkd.GetCurrentKey();
        std::string encMsg     = EncryptMessage(message, key);

        g_totalMessagesSent++;
        m_messageCount++;

        std::cout << "\n" << std::string(70, '-') << std::endl;
        std::cout << "CLIENT SENDING MESSAGE #" << (idx + 1) << std::endl;
        std::cout << std::string(70, '-') << std::endl;
        std::cout << "Time      : " << Simulator::Now().GetSeconds() << "s" << std::endl;
        std::cout << "Original  : " << message << std::endl;
        std::cout << "Key       : 0x" << std::hex << (int)key << std::dec << std::endl;
        std::cout << "Encrypted : " << PrintableString(encMsg) << std::endl;
        std::cout << "BER       : " << g_currentBER << "%" << std::endl;
        std::cout << "Status    : TRANSMITTED SECURELY" << std::endl;
        std::cout << std::string(70, '-') << "\n" << std::endl;

        Ptr<Packet> packet = Create<Packet>(
            (uint8_t*)encMsg.c_str(), encMsg.size());
        m_socket->Send(packet);
    }

    void HandleRead(Ptr<Socket> socket) {
        Ptr<Packet> packet;
        while ((packet = socket->Recv()))
            std::cout << "Client received echo from server\n" << std::endl;
    }

    Ptr<Socket> m_socket;
    Address     m_serverAddress;
    uint16_t    m_serverPort;
    Time        m_messageInterval;
    uint32_t    m_maxMessages;
    uint32_t    m_messageCount;
};

void PrintFinalStatistics() {
    double deliveryRate = (g_totalMessagesSent > 0) ?
                          (100.0 * g_totalMessagesReceived / g_totalMessagesSent) : 0.0;
    std::cout << "\n\n" << std::string(70, '=') << std::endl;
    std::cout << "SIMULATION STATISTICS" << std::endl;
    std::cout << std::string(70, '=') << std::endl;
    std::cout << "QKD Performance:" << std::endl;
    std::cout << "  Total Keys Generated   : " << g_totalKeysGenerated << std::endl;
    std::cout << "  Keys Discarded (Attack): " << g_keysDiscarded << std::endl;
    std::cout << "  Final BER              : " << std::fixed << std::setprecision(1)
              << g_currentBER << "%" << std::endl;
    std::cout << "\nMessage Delivery:" << std::endl;
    std::cout << "  Messages Sent          : " << g_totalMessagesSent << std::endl;
    std::cout << "  Messages Received      : " << g_totalMessagesReceived << std::endl;
    std::cout << "  Messages Blocked       : " << g_messagesBlocked << std::endl;
    std::cout << "  Messages Delayed       : " << g_messagesDelayed << std::endl;
    std::cout << "  Delivery Rate          : " << std::fixed << std::setprecision(1)
              << deliveryRate << "%" << std::endl;
    std::cout << "\nSecurity Status:" << std::endl;
    if (g_keysDiscarded > 0) {
        std::cout << "  ATTACKS DETECTED AND BLOCKED" << std::endl;
        std::cout << "  All delayed messages delivered after channel secured" << std::endl;
    } else {
        std::cout << "  NO ATTACKS DETECTED - COMMUNICATION SECURE" << std::endl;
    }
    std::cout << std::string(70, '=') << "\n" << std::endl;
}

int main(int argc, char *argv[]) {
    srand(time(NULL));

    std::cout << "\n" << std::string(70, '=') << std::endl;
    std::cout << "REALISTIC QUANTUM KEY DISTRIBUTION SECURE CHAT" << std::endl;
    std::cout << std::string(70, '=') << "\n" << std::endl;

    // Step 1: Number of messages
    uint32_t numMessages = 0;
    std::cout << "How many messages do you want to send? (1-20): ";
    std::cin >> numMessages;
    std::cin.ignore();
    if (numMessages < 1 || numMessages > 20) {
        std::cout << "Invalid! Using 5 messages." << std::endl;
        numMessages = 5;
    }

    // Step 2: Enter messages
    std::cout << "\nEnter your messages:\n" << std::endl;
    for (uint32_t i = 0; i < numMessages; i++) {
        std::string msg;
        std::cout << "Message #" << (i + 1) << ": ";
        std::getline(std::cin, msg);
        if (msg.empty()) {
            msg = "Message " + std::to_string(i + 1);
            std::cout << "  (Using default: " << msg << ")" << std::endl;
        }
        g_userMessages.push_back(msg);
    }

    // Step 3: Eavesdropping
    g_eavesdropFlags.resize(numMessages, false);

    std::cout << "\nEavesdropping Configuration:" << std::endl;
    char eavesdropChoice;
    std::cout << "Enable eavesdropper? (y/n): ";
    std::cin >> eavesdropChoice;
    std::cin.ignore();

    if (eavesdropChoice == 'y' || eavesdropChoice == 'Y') {
        std::cout << "\nEavesdropping Mode:" << std::endl;
        std::cout << "  1. Select specific messages" << std::endl;
        std::cout << "  2. Probabilistic (random based on probability)" << std::endl;
        std::cout << "Enter choice (1 or 2): ";
        char modeChoice;
        std::cin >> modeChoice;
        std::cin.ignore();

        if (modeChoice == '1') {
            // Selected messages
            std::cout << "\nEnter the message numbers to eavesdrop" << std::endl;
            std::cout << "(space-separated, e.g.  1 3 5), then press Enter: ";
            std::string line;
            std::getline(std::cin, line);
            std::istringstream iss(line);
            uint32_t num;
            while (iss >> num) {
                if (num >= 1 && num <= numMessages) {
                    g_eavesdropFlags[num - 1] = true;
                    std::cout << "  Message #" << num << " will be eavesdropped." << std::endl;
                }
            }
        } else {
            // Probabilistic
            int prob;
            std::cout << "\nEnter eavesdrop probability (0-100%): ";
            std::cin >> prob;
            std::cin.ignore();
            if (prob < 0)   prob = 0;
            if (prob > 100) prob = 100;
            std::cout << "\nRandomly selecting messages to eavesdrop...\n" << std::endl;
            for (uint32_t i = 0; i < numMessages; i++) {
                if (rand() % 100 < prob) {
                    g_eavesdropFlags[i] = true;
                    std::cout << "  Message #" << (i + 1) << " selected for eavesdropping." << std::endl;
                }
            }
            int count = 0;
            for (bool f : g_eavesdropFlags) if (f) count++;
            std::cout << "\nTotal eavesdropped messages: " << count
                      << " out of " << numMessages << std::endl;
        }
    } else {
        std::cout << "No eavesdropping — all messages will be sent normally.\n" << std::endl;
    }

    // Step 4: Interval (2-100 seconds)
    double messageInterval = 0;
    std::cout << "\nEnter time interval between messages (2-100 seconds): ";
    std::cin >> messageInterval;
    std::cin.ignore();
    if (messageInterval < 2.0 || messageInterval > 100.0) {
        messageInterval = 5.0;
        std::cout << "Invalid! Using 5 seconds." << std::endl;
    }

    // Print summary
    std::cout << "\n" << std::string(70, '-') << std::endl;
    std::cout << "SIMULATION PLAN:" << std::endl;
    std::cout << std::string(70, '-') << std::endl;
    for (uint32_t i = 0; i < numMessages; i++) {
        std::cout << "  Message #" << (i + 1) << ": \""
                  << g_userMessages[i] << "\"";
        if (g_eavesdropFlags[i])
            std::cout << "  [EAVESDROPPED — blocked for "
                      << (messageInterval - 1.0) << "s, sent at 1s mark]";
        std::cout << std::endl;
    }
    std::cout << std::string(70, '-') << "\n" << std::endl;

    std::cout << "Press Enter to start simulation...";
    std::cin.get();

    // sim time = client start (2s) + all messages + buffer
    double simTime = 2.0 + (numMessages * messageInterval) + 5.0;

    // ns-3 setup
    NodeContainer nodes;
    nodes.Create(2);

    WifiHelper wifi;
    wifi.SetStandard(WIFI_STANDARD_80211n);
    YansWifiChannelHelper wifiChannel = YansWifiChannelHelper::Default();
    YansWifiPhyHelper wifiPhy;
    wifiPhy.SetChannel(wifiChannel.Create());
    WifiMacHelper mac;
    mac.SetType("ns3::AdhocWifiMac");
    NetDeviceContainer devices = wifi.Install(wifiPhy, mac, nodes);

    MobilityHelper mobility;
    Ptr<ListPositionAllocator> posAlloc = CreateObject<ListPositionAllocator>();
    posAlloc->Add(Vector( 0.0, 0.0, 0.0));
    posAlloc->Add(Vector(50.0, 0.0, 0.0));
    mobility.SetPositionAllocator(posAlloc);
    mobility.SetMobilityModel("ns3::ConstantPositionMobilityModel");
    mobility.Install(nodes);

    InternetStackHelper internet;
    internet.Install(nodes);
    Ipv4AddressHelper address;
    address.SetBase("10.1.1.0", "255.255.255.0");
    Ipv4InterfaceContainer interfaces = address.Assign(devices);

    Ptr<SecureChatServer> serverApp = CreateObject<SecureChatServer>();
    serverApp->Setup(9);
    nodes.Get(0)->AddApplication(serverApp);
    serverApp->SetStartTime(Seconds(0.0));
    serverApp->SetStopTime(Seconds(simTime));

    Ptr<SecureChatClient> clientApp = CreateObject<SecureChatClient>();
    clientApp->Setup(Address(interfaces.GetAddress(0)), 9,
                     Seconds(messageInterval), numMessages);
    nodes.Get(1)->AddApplication(clientApp);
    clientApp->SetStartTime(Seconds(2.0));
    clientApp->SetStopTime(Seconds(simTime));

    Simulator::Stop(Seconds(simTime));
    Simulator::Run();

    PrintFinalStatistics();

    Simulator::Destroy();
    return 0;
}
ENDOFFILE