#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/applications-module.h"
#include "ns3/flow-monitor-module.h"
#include "ns3/ipv4-global-routing-helper.h"
#include "ns3/traffic-control-module.h"
#include "ns3/mobility-module.h"
#include <random>
#include <unordered_set>
#include <iomanip>
#include <fstream>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("FatTreeFCT");

enum PROTOCOL {
    TcpCubic,
    TcpNewReno,
    TcpBbr,
    TcpDctcp,
    ProtocolCount
};

std::string protocolName;

/* Helper function for install a TCP congestion control algorithm */
void SetTcpCongestionControl(int protocol) {
    switch (protocol) {
    case PROTOCOL::TcpCubic:
        protocolName = "TcpCubic";
        break;
    case PROTOCOL::TcpNewReno:
        protocolName = "TcpNewReno";
        break;
    case PROTOCOL::TcpBbr:
        protocolName = "TcpBbr";
        break;
    default:
        protocolName = "TcpDctcp";
        break;
    }
    Config::SetDefault("ns3::TcpL4Protocol::SocketType", StringValue("ns3::" + protocolName));
    std::cout << "\nProtocol: " << protocolName << std::endl;
}

using Pair = std::pair<int, int>;

bool traceQueue = false;
int queueThreshold = 5;

std::ofstream rttFile;
void RttTracer(Time oldRtt, Time newRtt) {
    double now = Simulator::Now().GetSeconds();
    rttFile << now << "\t" << newRtt.GetMilliSeconds() << std::endl;
    std::cout << "[RTT TRACE] Time: " << now << "s, RTT Changed: "
              << oldRtt.GetMilliSeconds() << " ms → "
              << newRtt.GetMilliSeconds() << " ms" << std::endl;
}

std::ofstream queueFile;
void QueueSizeTracer(uint32_t oldValue, uint32_t newValue) {
    uint32_t diff = (newValue > oldValue) ? (newValue - oldValue) : (oldValue - newValue);
    if (diff < static_cast<uint32_t>(queueThreshold))
        return;
    double now = Simulator::Now().GetSeconds();
    queueFile << now << "\t" << newValue << std::endl;
    std::cout << "[QUEUE SIZE] Time: " << now
              << "s, Queue Size Changed: "
              << oldValue << " → " << newValue << " packets" << std::endl;
}

void PeriodicQueueLogger(Ptr<QueueDisc> queue, int index, int queueNum, double interval) {
    double now = Simulator::Now().GetSeconds();
    uint32_t qSize = queue->GetCurrentSize().GetValue();
    queueFile << index << "\t" << queueNum << "\t" << now << "\t" << qSize << std::endl;
    /* Schedule next polling */
    Simulator::Schedule(Seconds(interval), &PeriodicQueueLogger, queue, index, queueNum, interval);
}

std::ofstream cwndFile;
void CwndTracer(uint32_t oldCwnd, uint32_t newCwnd) {
    if (newCwnd == 0 || newCwnd == 2000)
        return;         // No change in congestion window, skip logging
    double time = Simulator::Now().GetSeconds();
    cwndFile << time << "\t" << newCwnd << std::endl;
    std::cout << "[DEBUG] Time: " << time << "s, CWND Changed: " << oldCwnd << " -> " << newCwnd << std::endl;
}

void Track_Flow(Ptr<TcpSocketBase> socket) {
    socket->TraceConnectWithoutContext("CongestionWindow", MakeCallback(&CwndTracer));
    socket->TraceConnectWithoutContext("RTT", MakeCallback(&RttTracer));
}

int GetRandomNumber(int n) {
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> distrib(0, n);  // Range [0, n]
    return distrib(gen);
}

std::vector<int> GetRandomNumbers(int n, int x, int q) {
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> distrib(0, x);
    std::vector<int> result;
    for (int i = 0; i < n; ++i) {
        int num;
        do {
            num = distrib(gen);
        } while (num == q);
        result.push_back(num);
    }
    return result;
}

std::vector<Pair> GetRandomPairs(int n, int x) {
    if (n <= 0 || x < 1)
        throw std::invalid_argument("n must be > 0 and x must be >= 1.");
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dist(0, x);
    std::vector<Pair> randomPairs;
    for (int i = 0; i < n; ++i) {
        int first = dist(gen);
        int second;
        do {
            second = dist(gen);
        } while (second == first);
        randomPairs.emplace_back(first, second);
    }
    return randomPairs;
}

static uint32_t g_ecnMarkCount = 0;
std::ofstream ecnFile;
void EcnMarkTracer(Ptr<const QueueDiscItem> item, const char* reason) {
    double now = Simulator::Now().GetSeconds();
    static uint32_t ecnMarkCount = 0;
    ecnMarkCount++;
    ecnFile << now << "\t" << ecnMarkCount << std::endl;
    std::cout << "[ECN MARK] Time: " << now << "s, ECN Mark Count: " << ecnMarkCount << " Reason: " << reason << std::endl;
}

void PeriodicEcnLogger(double interval) {
    static uint32_t lastMarkCount = 0;
    double now = Simulator::Now().GetSeconds();
    uint32_t diff = g_ecnMarkCount - lastMarkCount;
    ecnFile << now << "\t" << g_ecnMarkCount << "\t" << diff << std::endl;
    lastMarkCount = g_ecnMarkCount;
    Simulator::Schedule(Seconds(interval), &PeriodicEcnLogger, interval);
}


/*
k                           Fat-tree switch port count (e.g., 4)
p2p_DataRate:               Link bandwidth (e.g., 10Gbps)
                            the maximum bandwidth of the network link ("pipe")
p2p_Delay:                  Link delay (e.g., 10us)
mode:                       Flow behavior:
                            0 = All to last host
                            1 = All to one random host
                            2 = Fully random
num_of_flows:               Number of concurrent flows (e.g., 100)
flowmonitor_start_time:     Simulation start time (e.g., 0)
simulation_stop_time:       Simulation duration (e.g., 15)
app_data_rate:              Flow-level app traffic rate (e.g., 100Mbps)
                            how fast the application tries to send data ("faucet")
app_packet_size:            Application packet size in bytes (e.g., 1000)
*/

void RunFatTreeSimulation(int k, std::string p2p_DataRate, std::string p2p_Delay, int mode, uint32_t num_of_flows,
            double flowmonitor_start_time, double simulation_stop_time,
            std::string app_data_rate, int app_packet_size) {
    NodeContainer coreSwitches, aggSwitches, edgeSwitches, hosts;
    NS_LOG_INFO("Starting the simulation...");

    /* Computes the number of core, aggregation, edge switches, and hosts based on the input k.
    * These define the size of the Fat-Tree data center topology. */
    uint32_t numPods = k;
    uint32_t numCoreSwitches = (k / 2) * (k / 2);
    uint32_t numAggSwitches = (k * k) / 2;
    uint32_t numEdgeSwitches = numAggSwitches;
    uint32_t numHosts = k * k * k / 4;
    uint32_t threshold_k = 2666;
    std::vector<NetDeviceContainer> link_vec;

    /* Create randomness by change the packet size: */
    app_packet_size = app_packet_size - (rand() % 6);

    if (protocolName == "TcpDctcp") {
        /*
        DCTCP is designed to react to early signs of congestion, so we want ECN marking to start when the queue is still shallow. 
        This enables DCTCP to keep queue occupancy low and avoid bufferbloat.
        */
        threshold_k = 20;
    } else {
        if (protocolName == "TcpCubic")
            Config::SetDefault("ns3::TcpSocketState::EnablePacing", BooleanValue(true));
        else
            Config::SetDefault("ns3::TcpSocketState::EnablePacing", BooleanValue(false));
        Config::SetDefault("ns3::TcpSocketState::MaxPacingRate", DataRateValue(DataRate("1Gb/s")));
    }

    if (protocolName == "TcpNewReno") {
        Config::SetDefault("ns3::TcpSocket::InitialCwnd", UintegerValue(6));
        Config::SetDefault("ns3::TcpSocketBase::LimitedTransmit", BooleanValue(true));
        Config::SetDefault("ns3::TcpSocketBase::ReTxThreshold", UintegerValue(2));
    } else if (protocolName == "TcpCubic") {
        Config::SetDefault("ns3::TcpSocket::InitialCwnd", UintegerValue(2));
    }

    Config::SetDefault("ns3::TcpL4Protocol::RecoveryType", StringValue("ns3::TcpClassicRecovery"));
    Config::SetDefault("ns3::TcpSocket::SegmentSize", UintegerValue(app_packet_size));
    Config::SetDefault("ns3::TcpSocket::DelAckCount", UintegerValue(1));    // for two packets return one ack
    GlobalValue::Bind("ChecksumEnabled", BooleanValue(false));
    Config::SetDefault("ns3::RedQueueDisc::UseEcn", BooleanValue(true));
    Config::SetDefault("ns3::RedQueueDisc::Gentle", BooleanValue(false));
    Config::SetDefault("ns3::RedQueueDisc::UseHardDrop", BooleanValue(false));
    Config::SetDefault("ns3::RedQueueDisc::MeanPktSize", UintegerValue(app_packet_size));
    /* Why 2666? The If every packet is 1500 bytes (max) and we want 4MB max, it means up to 2666p. */
    Config::SetDefault("ns3::RedQueueDisc::MaxSize", QueueSizeValue(QueueSize("2666p")));
    Config::SetDefault("ns3::RedQueueDisc::QW", DoubleValue(1));
    Config::SetDefault("ns3::RedQueueDisc::MinTh", DoubleValue(threshold_k));
    Config::SetDefault("ns3::RedQueueDisc::MaxTh", DoubleValue(threshold_k));

    TrafficControlHelper tchRed1;
    tchRed1.SetRootQueueDisc("ns3::RedQueueDisc",
                             "LinkBandwidth", StringValue(p2p_DataRate),
                             "LinkDelay", StringValue(p2p_Delay),
                             "MinTh", DoubleValue(threshold_k),
                             "MaxTh", DoubleValue(threshold_k));

    /* Nodes */
    coreSwitches.Create(numCoreSwitches);
    aggSwitches.Create(numAggSwitches);
    edgeSwitches.Create(numEdgeSwitches);
    hosts.Create(numHosts);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue(p2p_DataRate));
    p2p.SetChannelAttribute("Delay", StringValue(p2p_Delay));

    /* Internet Stack */
    InternetStackHelper internet;
    internet.Install(coreSwitches);
    internet.Install(aggSwitches);
    internet.Install(edgeSwitches);
    internet.Install(hosts);

    int link_index = 0;
    /* Core to Aggregation Links */
    for (uint32_t pod = 0; pod < numPods; ++pod) {
        for (uint32_t i = 0; i < static_cast<uint32_t>(k / 2); ++i) {
            for (uint32_t j = 0; j < static_cast<uint32_t>(k / 2); ++j) {
                uint32_t coreIndex = i * (k / 2) + j;
                uint32_t aggIndex = pod * (k / 2) + i;
                NetDeviceContainer link = p2p.Install(coreSwitches.Get(coreIndex), aggSwitches.Get(aggIndex));
                link_vec.push_back(link);
                Ptr<QueueDisc> queueDisc1 = tchRed1.Install(link.Get(1)).Get(0);
                Ptr<QueueDisc> queueDisc0 = tchRed1.Install(link.Get(0)).Get(0);
                Simulator::Schedule(Seconds(2.0), &PeriodicQueueLogger, queueDisc0, 0, link_index, 0.05);
                Simulator::Schedule(Seconds(2.0), &PeriodicQueueLogger, queueDisc1, 1, link_index, 0.05);
                if (protocolName == "TcpDctcp")
                    queueDisc1->TraceConnectWithoutContext("Mark", MakeCallback(&EcnMarkTracer));
                link_index++;
            }
        }
    }
    link_index = 0;
    /* Aggregation to Edge Links */
    for (uint32_t pod = 0; pod < numPods; ++pod) {
        for (uint32_t i = 0; i < static_cast<uint32_t>(k / 2); ++i) {
            for (uint32_t j = 0; j < static_cast<uint32_t>(k / 2); ++j) {
                uint32_t aggIndex = pod * (k / 2) + i;
                uint32_t edgeIndex = pod * (k / 2) + j;
                NetDeviceContainer link = p2p.Install(aggSwitches.Get(aggIndex), edgeSwitches.Get(edgeIndex));
                link_vec.push_back(link);
                Ptr<QueueDisc> queueDisc1 = tchRed1.Install(link.Get(1)).Get(0);
                Ptr<QueueDisc> queueDisc0 = tchRed1.Install(link.Get(0)).Get(0);
                Simulator::Schedule(Seconds(2.0), &PeriodicQueueLogger, queueDisc0, 0, link_index, 0.05);
                Simulator::Schedule(Seconds(2.0), &PeriodicQueueLogger, queueDisc1, 1, link_index, 0.05);
                if (protocolName == "TcpDctcp")
                    queueDisc1->TraceConnectWithoutContext("Mark", MakeCallback(&EcnMarkTracer));
                link_index++;
            }
        }
    }
    link_index = 0;
    /* Edge to Host Links */
    for (uint32_t pod = 0; pod < numPods; ++pod) {
        for (uint32_t edgeIndex = pod * (k / 2); edgeIndex < (pod + 1) * (k / 2); ++edgeIndex) {
            for (uint32_t i = 0; i < static_cast<uint32_t>(k / 2); ++i) {
                uint32_t hostIndex = edgeIndex * (k / 2) + i;
                NetDeviceContainer link = p2p.Install(edgeSwitches.Get(edgeIndex), hosts.Get(hostIndex));
                link_vec.push_back(link);
                Ptr<QueueDisc> queueDisc1 = tchRed1.Install(link.Get(1)).Get(0);
                Ptr<QueueDisc> queueDisc0 = tchRed1.Install(link.Get(0)).Get(0);
                Simulator::Schedule(Seconds(2.0), &PeriodicQueueLogger, queueDisc0, 0, link_index, 0.05);
                Simulator::Schedule(Seconds(2.0), &PeriodicQueueLogger, queueDisc1, 1, link_index, 0.05);
                if (protocolName == "TcpDctcp")
                    queueDisc1->TraceConnectWithoutContext("Mark", MakeCallback(&EcnMarkTracer));
                link_index++;
            }
        }
    }
    /* Assign IP Addresses */
    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.0.0.0", "255.255.255.0");
    for (uint32_t pod = 0; pod < link_vec.size(); ++pod) {
        Ipv4InterfaceContainer interface = ipv4.Assign(link_vec[pod]);
        ipv4.NewNetwork();
    }

    /* Enable Routing */
    Ipv4GlobalRoutingHelper::PopulateRoutingTables();

    MobilityHelper mobility;
    mobility.SetMobilityModel("ns3::ConstantPositionMobilityModel");
    mobility.Install(coreSwitches);
    mobility.Install(aggSwitches);
    mobility.Install(edgeSwitches);
    mobility.Install(hosts);

    /* Connections between servers */
    uint16_t basePort = 50000;
    std::vector<ApplicationContainer> sinkApps;
    std::vector<ApplicationContainer> sourceApps;
    int reciever_number = 0;

    /* All to last host */
    if (mode == 0) {
        Config::SetDefault("ns3::TcpSocket::SegmentSize", UintegerValue(app_packet_size));
        Config::SetDefault("ns3::RedQueueDisc::MeanPktSize", UintegerValue(app_packet_size));
        for (uint32_t i = 0; i < num_of_flows; ++i) {
            uint16_t port = basePort + i;
            if ((i % hosts.GetN()) == ((hosts.GetN() - 1) % hosts.GetN()))
                continue;
            Ptr<Node> sender = hosts.Get(i % hosts.GetN());
            Ptr<Node> receiver = hosts.Get((hosts.GetN() - 1) % hosts.GetN());
            Address sinkAddress(InetSocketAddress(receiver->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal(), port));
            PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkAddress);
            ApplicationContainer sinkApp = sinkHelper.Install(receiver);
            sinkApp.Start(Seconds(1.0));
            sinkApp.Stop(Seconds(simulation_stop_time));
            sinkApps.push_back(sinkApp);
            BulkSendHelper bulkSender("ns3::TcpSocketFactory", sinkAddress);
            bulkSender.SetAttribute("MaxBytes", UintegerValue(0));
            ApplicationContainer sourceApp = bulkSender.Install(sender);
            sourceApp.Start(Seconds(2.0));
            sourceApp.Stop(Seconds(simulation_stop_time - 1));
            if (i == 0) { // Only trace the first flow
                Ptr<Application> app = sourceApp.Get(0);
                Ptr<BulkSendApplication> bulkApp = DynamicCast<BulkSendApplication>(app);
                if (bulkApp) {
                    Simulator::Schedule(Seconds(2.01), [bulkApp]() {
                        Ptr<Socket> bulkSocket = bulkApp->GetSocket();
                        Ptr<TcpSocketBase> tcpSocketBase = DynamicCast<TcpSocketBase>(bulkSocket);
                        if (tcpSocketBase) {
                            std::cout << "[DEBUG] Attaching cwnd tracer to connection 0 (Sender Node " << bulkApp->GetNode()->GetId() << ")" << std::endl;
                            Track_Flow(tcpSocketBase);
                        } else {
                            std::cerr << "[ERROR] Could not cast BulkSend socket to TcpSocketBase!" << std::endl;
                        }
                    });
                } else {
                    std::cerr << "[ERROR] Could not retrieve BulkSendApplication instance!" << std::endl;
                }
            }
        }
    } else if (mode == 1) { // All to one random host
        reciever_number = GetRandomNumber(hosts.GetN() - 1);
        Ptr<Node> receiver = hosts.Get(reciever_number);
        std::vector<int> randomNumbers = GetRandomNumbers(num_of_flows, hosts.GetN() - 1, reciever_number);
    for (size_t i = 0; i < randomNumbers.size(); i++) {
            Ptr<Node> sender = hosts.Get(randomNumbers[i]);
            uint16_t port = basePort + i;
            Address sinkAddress(InetSocketAddress(receiver->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal(), port));
            PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkAddress);
            ApplicationContainer sinkApp = sinkHelper.Install(receiver);
            sinkApp.Start(Seconds(1.0));
            sinkApp.Stop(Seconds(simulation_stop_time));
            sinkApps.push_back(sinkApp);
            BulkSendHelper bulkSender("ns3::TcpSocketFactory", sinkAddress);
            bulkSender.SetAttribute("MaxBytes", UintegerValue(0));
            ApplicationContainer sourceApp = bulkSender.Install(sender);
            sourceApp.Start(Seconds(2.0));
            sourceApp.Stop(Seconds(simulation_stop_time - 1));
            if (i == 1) { // Only trace the first flow
                Ptr<Application> app = sourceApp.Get(0);
                Ptr<BulkSendApplication> bulkApp = DynamicCast<BulkSendApplication>(app);
                if (bulkApp) {
                    Simulator::Schedule(Seconds(2.01), [bulkApp]() {
                        Ptr<Socket> bulkSocket = bulkApp->GetSocket();
                        Ptr<TcpSocketBase> tcpSocketBase = DynamicCast<TcpSocketBase>(bulkSocket);
                        if (tcpSocketBase) {
                            std::cout << "[DEBUG] Attaching cwnd tracer to connection 0 (Sender Node " << bulkApp->GetNode()->GetId() << ")" << std::endl;
                            Track_Flow(tcpSocketBase);
                        } else {
                            std::cerr << "[ERROR] Could not cast BulkSend socket to TcpSocketBase!" << std::endl;
                        }
                    });
                } else {
                    std::cerr << "[ERROR] Could not retrieve BulkSendApplication instance!" << std::endl;
                }
            }
        }
    } else if (mode == 2) { // Fully random
        std::vector<Pair> random_pairs = GetRandomPairs(num_of_flows, hosts.GetN() - 1);
    for (size_t i = 0; i < random_pairs.size(); i++) {
            uint16_t port = basePort + i;
            Ptr<Node> receiver = hosts.Get(random_pairs[i].first);
            Ptr<Node> sender = hosts.Get(random_pairs[i].second);
            Address sinkAddress(InetSocketAddress(receiver->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal(), port));
            PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkAddress);
            ApplicationContainer sinkApp = sinkHelper.Install(receiver);
            sinkApp.Start(Seconds(1.0));
            sinkApp.Stop(Seconds(simulation_stop_time));
            sinkApps.push_back(sinkApp);
            BulkSendHelper bulkSender("ns3::TcpSocketFactory", sinkAddress);
            bulkSender.SetAttribute("MaxBytes", UintegerValue(0)); // Unlimited data
            ApplicationContainer sourceApp = bulkSender.Install(sender);
            sourceApp.Start(Seconds(2.0));
            sourceApp.Stop(Seconds(simulation_stop_time - 1));
            if (i == 0) { // Only trace the first flow
                Ptr<Application> app = sourceApp.Get(0);
                Ptr<BulkSendApplication> bulkApp = DynamicCast<BulkSendApplication>(app);
                if (bulkApp) {
                    Simulator::Schedule(Seconds(2.01), [bulkApp]() {
                        Ptr<Socket> bulkSocket = bulkApp->GetSocket();
                        Ptr<TcpSocketBase> tcpSocketBase = DynamicCast<TcpSocketBase>(bulkSocket);
                        if (tcpSocketBase) {
                            std::cout << "[DEBUG] Attaching cwnd tracer to connection 0 (Sender Node " << bulkApp->GetNode()->GetId() << ")" << std::endl;
                            Track_Flow(tcpSocketBase);
                        } else {
                            std::cerr << "[ERROR] Could not cast BulkSend socket to TcpSocketBase!" << std::endl;
                        }
                    });
                } else {
                    std::cerr << "[ERROR] Could not retrieve BulkSendApplication instance!" << std::endl;
                }
            }
        }
    } else { // All to one fixed host (e.g., host 5)
        uint32_t reciever_number = 5 % hosts.GetN();
        for (uint32_t i = 0; i < num_of_flows; ++i) {
            uint16_t port = basePort + i;
            if ((i % hosts.GetN()) == (reciever_number))
                continue; // Skip if sender is the same as receiver
            Ptr<Node> sender = hosts.Get(i % hosts.GetN());
            Ptr<Node> receiver = hosts.Get(reciever_number);
            Address sinkAddress(InetSocketAddress(receiver->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal(), port));
            PacketSinkHelper sinkHelper("ns3::TcpSocketFactory", sinkAddress);
            ApplicationContainer sinkApp = sinkHelper.Install(receiver);
            sinkApp.Start(Seconds(1.0));
            sinkApp.Stop(Seconds(simulation_stop_time));
            sinkApps.push_back(sinkApp);
            BulkSendHelper bulkSender("ns3::TcpSocketFactory", sinkAddress);
            bulkSender.SetAttribute("MaxBytes", UintegerValue(0));
            ApplicationContainer sourceApp = bulkSender.Install(sender);
            sourceApp.Start(Seconds(2.0));
            sourceApp.Stop(Seconds(simulation_stop_time - 1));
            if (i == 0) { // Only trace the first flow
                Ptr<Application> app = sourceApp.Get(0);
                Ptr<BulkSendApplication> bulkApp = DynamicCast<BulkSendApplication>(app);
                if (bulkApp) {
                    Simulator::Schedule(Seconds(2.01), [bulkApp]() {
                        Ptr<Socket> bulkSocket = bulkApp->GetSocket();
                        Ptr<TcpSocketBase> tcpSocketBase = DynamicCast<TcpSocketBase>(bulkSocket);
                        if (tcpSocketBase) {
                            std::cout << "[DEBUG] Attaching cwnd tracer to connection 0 (Sender Node " << bulkApp->GetNode()->GetId() << ")" << std::endl;
                            Track_Flow(tcpSocketBase);
                        } else {
                            std::cerr << "[ERROR] Could not cast BulkSend socket to TcpSocketBase!" << std::endl;
                        }
                    });
                } else {
                    std::cerr << "[ERROR] Could not retrieve BulkSendApplication instance!" << std::endl;
                }
            }
        }
    }

    /* Flow Monitor */
    uint32_t j = 0;
    float AvgThroughput = 0;
    Time Delay = Seconds(0);
    uint32_t ReceivedPackets = 0;
    FlowMonitorHelper flowmon;
    float packet_loss_rate = 0;
    Ptr<FlowMonitor> monitor = flowmon.InstallAll();
    Simulator::Schedule(Seconds(flowmonitor_start_time), [monitor]() {
        monitor->StartRightNow();
    });
    Simulator::Schedule(Seconds(simulation_stop_time + 10), [monitor]() {
        monitor->StopRightNow();
    });
    Simulator::Stop(Seconds(simulation_stop_time + 10));
    Simulator::Run();

    Ptr<Ipv4FlowClassifier> classifier = DynamicCast<Ipv4FlowClassifier>(flowmon.GetClassifier());
    FlowMonitor::FlowStatsContainer stats = monitor->GetFlowStats();
    for (auto iter = stats.begin(); iter != stats.end(); ++iter) {
        /* Ipv4FlowClassifier::FiveTuple t = classifier->FindFlow(iter->first); */
        packet_loss_rate += (iter->second.txPackets - iter->second.rxPackets) * 100.0 / static_cast<double>(iter->second.txPackets);
        Delay = Delay + (iter->second.delaySum);
        ReceivedPackets = ReceivedPackets + (iter->second.rxPackets);
        AvgThroughput = AvgThroughput + (iter->second.rxBytes * 8.0 / (iter->second.timeLastRxPacket.GetSeconds() - iter->second.timeFirstTxPacket.GetSeconds()) / 1024);
        j = j + 1;
        if (j == num_of_flows)
            break;
    }
    packet_loss_rate = packet_loss_rate / j;
    AvgThroughput = AvgThroughput / j;
    std::cout << "--------Total Results of the simulation----------" << std::endl;
    std::cout << "Protocol: " << protocolName << std::endl;
    std::cout << "Average Throughput =" << AvgThroughput << "Kbps" << std::endl;
    std::cout << "End to End Delay =" << Delay.GetSeconds() / ReceivedPackets << std::endl;
    std::cout << "Average packet loss rate = " << packet_loss_rate << "% " << std::endl;

    /* Output results to file */
    std::string filename = "scratch/results_" + protocolName + ".txt";
    std::ofstream outputFile(filename, std::ios::app);
    if (!outputFile.is_open()) {
        std::cout << "Error: Could not open file output.txt for appending" << std::endl;
        return;
    }
    if (mode == 1)
        outputFile << "Server number = " << reciever_number << "\t";
    outputFile << AvgThroughput << "\t";
    outputFile << Delay.GetSeconds() / ReceivedPackets << "\t";
    outputFile << packet_loss_rate << std::endl;
    outputFile.close();

    Simulator::Destroy();
    cwndFile.close();
    return;
}

/*
Our working points:

Mode 0: All to last host
    ./ns3 run scratch/setup.cc -- 1 4 50Mbps 10us 0 80 0 30 500Mbps 1460        // New-reno
    ./ns3 run scratch/setup.cc -- 0 4 50Mbps 10us 0 75 0 30 500Mbps 1460        // Cubic

Mode 1: All to one random host
    ./ns3 run scratch/setup.cc -- 1 4 50Mbps 10us 1 75 0 30 500Mbps 1460        // New-reno
    ./ns3 run scratch/setup.cc -- 0 4 50Mbps 10us 1 75 0 30 500Mbps 1460        // Cubic

BBR:
    ./ns3 run scratch/setup.cc -- 2 4 120Mbps 10us 0 16 0 30 400Mbps 1460       // BBR BIG PACKETS
    ./ns3 run scratch/setup.cc -- 2 4 1Mbps 10us 0 1 0 30 1Gbps 70              // BBR SMALL PACKETS
*/

/*
Example command to run, from the ns-3 root directory:
./ns3 run scratch/setup.cc -- 1 4 50Mbps 10us 10 75 0 30 500Mbps 1460
*/

int main(int argc, char *argv[]) {
        if (argc < 10) {
        std::cerr << "Usage: " << argv[0] << " <protocolNumber> <k> <p2p_DataRate> <p2p_Delay> <mode> <num_of_flows> <flowmonitor_start_time> <simulation_stop_time> <app_data_rate> <app_packet_size>" << std::endl;
        return 1;
    }

    int protocolNumber = atoi(argv[1]);
    int k = atoi(argv[2]);
    std::string p2p_DataRate = argv[3];
    std::string p2p_Delay = argv[4];
    int mode = atoi(argv[5]);
    uint32_t num_of_flows = static_cast<uint32_t>(atoi(argv[6]));
    double flowmonitor_start_time = atof(argv[7]);
    double simulation_stop_time = atof(argv[8]);
    std::string app_data_rate = argv[9];
    int app_packet_size = atoi(argv[10]);

    if (protocolNumber < 0 || protocolNumber >= PROTOCOL::ProtocolCount) {
        std::cerr << "Error: Invalid protocol number. Must be between 0 and " << PROTOCOL::ProtocolCount - 1 << "." << std::endl;
        return 1;
    }

    SetTcpCongestionControl(protocolNumber);
    traceQueue = true;
    rttFile.open("scratch/" + protocolName + "_rtt.txt", std::ios::out);
    queueFile.open("scratch/" + protocolName + "_queue_size.txt", std::ios::out);
    cwndFile.open("scratch/" + protocolName + "_cwnd.txt", std::ios::out);
    if (protocolName == "TcpDctcp")
        ecnFile.open("scratch/" + protocolName + "_ecn.txt", std::ios::out);

    RunFatTreeSimulation(k, p2p_DataRate, p2p_Delay, mode, num_of_flows, flowmonitor_start_time, simulation_stop_time, app_data_rate, app_packet_size);

    rttFile.close();
    queueFile.close();
    cwndFile.close();
    if (protocolName == "TcpDctcp")
        ecnFile.close();

    std::cout << std::endl;
    return 0;
}