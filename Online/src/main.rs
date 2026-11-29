use anyhow::{Result, anyhow, bail, ensure};
use iroh::{Endpoint, RelayMode, RelayUrl, TransportAddr, endpoint::{Connection, presets}};
use iroh_tickets::{Ticket, endpoint::EndpointTicket};
use std::{collections::HashMap, io::{self, BufRead}, time::Duration};
use tokio::{sync::mpsc, time::{self, timeout}};

const ALPN: &[u8] = b"mapwar/kannai/9";
const INVITE: &str = "mapwar9-";
const MAX_PLAYERS: u8 = 10; // Slot zero belongs to the host.
const MAX_FRAME: usize = 2048;
type Sender = mpsc::Sender<String>;

#[derive(Default)]
struct LocalSendStats {
    urgent_attempts: u64,
    urgent_rejected: u64,
    queue_full_reported: bool,
}

fn print_netstat(slot: u8, conn: &Connection, regional: Option<&RelayUrl>, sends: &LocalSendStats) {
    // These are QUIC's cumulative loss decisions, not a measurement of physical UDP loss.
    let stats = conn.stats();
    let paths = conn.paths();
    let selected = paths.iter().find(|path| path.is_selected());
    let (kind, rtt_us) = if let Some(path) = selected {
        let kind = match path.remote_addr() {
            TransportAddr::Ip(_) => "DIRECT",
            TransportAddr::Relay(url) if Some(url) == regional => "REGIONAL",
            _ => "RELAY",
        };
        (kind, path.rtt().as_micros().min(i32::MAX as u128))
    } else {
        ("UNKNOWN", 0)
    };
    println!("NETSTAT {slot} {kind} {rtt_us} {} {} {} {} {} {} {} {}",
        stats.sent_packets, stats.lost_packets, stats.sent_bytes, stats.lost_bytes,
        stats.udp_tx.datagrams, stats.udp_rx.datagrams,
        sends.urgent_attempts, sends.urgent_rejected);
}

enum Event { Up(u8, Connection), Data(u8, String), Fast(u8, String), Down(u8, bool) }

fn urgent_record(data: &str, from_host: bool) -> bool {
    if from_host { data.starts_with("SHOT ") || data.starts_with("H ") || data.starts_with("MOTION ") }
    else { data.starts_with("MOVES ") }
}

fn regional_relay() -> Result<Option<RelayUrl>> {
    let Ok(configured) = std::env::var("MAPWAR_REGIONAL_RELAY") else { return Ok(None) };
    if configured.trim().is_empty() { return Ok(None); }
    let url: RelayUrl = configured.trim().parse()?;
    let local_http = url.scheme() == "http" && matches!(url.host_str(), Some("127.0.0.1" | "[::1]" | "localhost" | "localhost."));
    ensure!(url.scheme() == "https" || local_http, "regional relay must use HTTPS");
    Ok(Some(url))
}

async fn serve_link(conn: Connection, slot: u8, mut outgoing: mpsc::Receiver<String>,
                    events: &mpsc::Sender<Event>) -> Result<()> {
    let (mut tx, mut rx) = timeout(Duration::from_secs(10), async {
        let (mut tx, mut rx) = if slot == 0 { conn.open_bi().await? } else { conn.accept_bi().await? };
        if slot == 0 { tx.write_all(b"M").await?; }
        let mut magic = [0];
        rx.read_exact(&mut magic).await?;
        ensure!(magic == *b"M", "version");
        if slot != 0 { tx.write_all(b"M").await?; }
        anyhow::Ok((tx, rx))
    }).await??;
    events.send(Event::Up(slot, conn.clone())).await?;
    let datagrams = async {
        loop {
            let bytes = conn.read_datagram().await?;
            if bytes.len() <= MAX_FRAME && bytes.iter().all(|b| (32..=126).contains(b)) {
                let data = std::str::from_utf8(&bytes)?;
                if urgent_record(data, slot == 0) {
                    events.send(Event::Fast(slot, data.to_owned())).await?;
                }
            }
        }
        #[allow(unreachable_code)] anyhow::Ok(())
    };
    let read = async {
        loop {
            let mut length = [0; 2];
            rx.read_exact(&mut length).await?;
            let len = u16::from_be_bytes(length) as usize;
            ensure!((1..=MAX_FRAME).contains(&len), "frame size");
            let mut data = vec![0; len];
            rx.read_exact(&mut data).await?;
            ensure!(data.iter().all(|b| (32..=126).contains(b)), "invalid frame");
            events.send(Event::Data(slot, String::from_utf8(data)?)).await?;
        }
        #[allow(unreachable_code)] anyhow::Ok(())
    };
    let write = async {
        while let Some(line) = outgoing.recv().await {
            let mut frame = Vec::with_capacity(line.len() + 2);
            frame.extend_from_slice(&(line.len() as u16).to_be_bytes());
            frame.extend_from_slice(line.as_bytes());
            timeout(Duration::from_secs(4), tx.write_all(&frame)).await??;
        }
        anyhow::Ok(())
    };
    let result = tokio::select! { v = read => v, v = write => v, v = datagrams => v };
    conn.close(0u32.into(), b"left");
    result
}

async fn run() -> Result<()> {
    let mut args = std::env::args().skip(1);
    let role = args.next().unwrap_or_default();
    let host = role == "host";
    ensure!(host || role == "join", "role");
    let regional = regional_relay()?;
    let mode = regional.as_ref().map_or(RelayMode::Default, |url| {
        let map = RelayMode::Default.relay_map();
        map.extend(&RelayMode::custom([url.clone()]).relay_map());
        RelayMode::Custom(map)
    });
    let mut builder = Endpoint::builder(presets::Minimal).relay_mode(mode).alpns(vec![ALPN.to_vec()]);
    // Also supports networks that explicitly require relay-only traffic.
    if std::env::var_os("MAPWAR_RELAY_ONLY").is_some() { builder = builder.clear_ip_transports(); }
    let ep = builder.bind().await?;
    let (input, mut commands) = mpsc::channel::<String>(128);
    std::thread::spawn(move || {
        for line in io::stdin().lock().lines().map_while(Result::ok) {
            if line.len() <= MAX_FRAME + 16 && input.blocking_send(line).is_err() { break; }
        }
    });
    let (events, mut incoming) = mpsc::channel::<Event>(128);
    let mut links = HashMap::<u8, Sender>::new();
    let mut connected = HashMap::<u8, Connection>::new();
    let mut send_stats = HashMap::<u8, LocalSendStats>::new();
    if host {
        let _ = timeout(Duration::from_secs(10), ep.online()).await;
        let addr = ep.addr();
        let mode = if addr.relay_urls().next().is_some() { "internet" } else { "direct" };
        println!("ROOM {} {}{}", mode, INVITE, EndpointTicket::new(addr).encode_string());
    } else {
        let invite = args.next().unwrap_or_default();
        let code = invite.strip_prefix(INVITE).ok_or_else(|| anyhow!("invalid invite"))?;
        ensure!(code.len() < 2048, "invalid invite");
        let ticket = EndpointTicket::decode_string(code)?;
        let addr = ticket.endpoint_addr();
        let conn = match timeout(Duration::from_secs(12), ep.connect(addr.clone(), ALPN)).await {
            Ok(Ok(conn)) => conn,
            _ => timeout(Duration::from_secs(15), ep.connect(addr.clone(), ALPN)).await??,
        };
        let (tx, rx) = mpsc::channel(32);
        links.insert(0, tx);
        let bus = events.clone();
        tokio::spawn(async move {
            let _ = serve_link(conn.clone(), 0, rx, &bus).await;
            let full = conn.close_reason().is_some_and(|r| r.to_string().contains("room full"));
            let _ = bus.send(Event::Down(0, full)).await;
        });
    }
    let mut stats_tick = time::interval(Duration::from_secs(2));
    stats_tick.set_missed_tick_behavior(time::MissedTickBehavior::Skip);
    stats_tick.tick().await; // Consume the immediate first tick.
    loop {
        tokio::select! {
            _ = stats_tick.tick() => {
                for (slot, conn) in &connected {
                    if let Some(sends) = send_stats.get(slot) {
                        print_netstat(*slot, conn, regional.as_ref(), sends);
                    }
                }
            }
            command = commands.recv() => {
                let Some(line) = command else { break };
                if line == "QUIT" { break; }
                let mut parts = line.splitn(3, ' ');
                let verb = parts.next();
                let slot = parts.next().and_then(|s| s.parse::<u8>().ok());
                if let (Some(slot), Some(data)) = (slot, parts.next()) {
                    if verb == Some("DGRAM") && urgent_record(data, host) {
                        if let Some(conn) = connected.get(&slot) {
                            let sends = send_stats.entry(slot).or_default();
                            sends.urgent_attempts += 1;
                            if conn.max_datagram_size().is_some_and(|max| data.len() <= max.min(MAX_FRAME)) {
                                if conn.send_datagram(data.to_owned().into_bytes().into()).is_err() {
                                    sends.urgent_rejected += 1;
                                }
                            } else {
                                sends.urgent_rejected += 1;
                            }
                        }
                    } else if verb == Some("PATH") {
                        if let Some(conn) = connected.get(&slot)
                            && let Some(path) = conn.paths().iter().find(|p| p.is_selected()) {
                            let kind = match path.remote_addr() {
                                TransportAddr::Ip(_) => "DIRECT",
                                TransportAddr::Relay(url) if Some(url) == regional.as_ref() => "REGIONAL",
                                _ => "RELAY",
                            };
                            println!("PATH {slot} {kind} {}", path.rtt().as_micros());
                        }
                    } else if verb == Some("SEND") && data.len() <= MAX_FRAME && let Some(tx) = links.get(&slot) {
                        if let Err(error) = tx.try_send(data.to_owned()) {
                            if matches!(error, mpsc::error::TrySendError::Full(_)) {
                                let sends = send_stats.entry(slot).or_default();
                                if !sends.queue_full_reported {
                                    println!("QUEUE_FULL {slot}");
                                    sends.queue_full_reported = true;
                                }
                            }
                            // Keep the slot reserved until its task reports Down.
                            // Closing its sender also releases a stalled writer.
                            let (closed, _) = mpsc::channel(1);
                            links.insert(slot, closed);
                        }
                    }
                }
            }
            attempt = ep.accept(), if host => {
                let Some(attempt) = attempt else { break };
                let Some(slot) = (1..MAX_PLAYERS).find(|s| !links.contains_key(s)) else {
                    attempt.refuse();
                    continue;
                };
                let (tx, rx) = mpsc::channel(32);
                links.insert(slot, tx);
                let bus = events.clone();
                tokio::spawn(async move {
                    if let Ok(Ok(conn)) = timeout(Duration::from_secs(8), attempt).await {
                        let _ = serve_link(conn, slot, rx, &bus).await;
                    }
                    let _ = bus.send(Event::Down(slot, false)).await;
                });
            }
            event = incoming.recv() => match event {
                Some(Event::Up(slot, conn)) => {
                    connected.insert(slot, conn);
                    send_stats.insert(slot, LocalSendStats::default());
                    println!("UP {slot}");
                }
                Some(Event::Data(slot, data)) => println!("DATA {slot} {data}"),
                Some(Event::Fast(slot, data)) => println!("FASTDATA {slot} {data}"),
                Some(Event::Down(slot, full)) => {
                    if let Some(conn) = connected.get(&slot)
                        && let Some(sends) = send_stats.get(&slot) {
                        print_netstat(slot, conn, regional.as_ref(), sends);
                    }
                    links.remove(&slot); connected.remove(&slot);
                    send_stats.remove(&slot);
                    println!("DOWN {slot}");
                    if !host { if full { bail!("room full"); } break; }
                }
                None => break,
            },
        }
    }
    ep.close().await;
    Ok(())
}

#[tokio::main(worker_threads = 2)]
async fn main() {
    if let Err(err) = run().await {
        eprintln!("{err:#}");
        println!("ERROR");
        std::process::exit(1);
    }
}
