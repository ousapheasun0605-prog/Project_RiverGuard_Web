import { createContext, useCallback, useContext, useEffect, useRef, useState } from "react";
import { wsUrl } from "./api";

// One WebSocket for the whole app: live telemetry in, commands out.
const BoatContext = createContext(null);
const TRAIL_MAX = 600;
const ONLINE_TIMEOUT_MS = 20000;
const TRAIL_MIN_STEP_M = 1.5; // ignore GPS jitter smaller than this
const TRAIL_KEY = "rg-trail";

const loadTrail = () => {
  try {
    const saved = JSON.parse(localStorage.getItem(TRAIL_KEY));
    return Array.isArray(saved) ? saved : [];
  } catch {
    return [];
  }
};

const metersBetween = ([a1, o1], [a2, o2]) => {
  const k = Math.PI / 180;
  const x = (o2 - o1) * k * Math.cos(((a1 + a2) / 2) * k);
  const y = (a2 - a1) * k;
  return Math.hypot(x, y) * 6371000;
};

export function BoatProvider({ children }) {
  const [connected, setConnected] = useState(false);
  const [telemetry, setTelemetry] = useState(null);
  const [lastSeenAt, setLastSeenAt] = useState(null);
  const [log, setLog] = useState([]);
  const [trail, setTrail] = useState(loadTrail);
  const [missionEvent, setMissionEvent] = useState(null);
  const [lastError, setLastError] = useState(null);
  const [now, setNow] = useState(() => Date.now());
  const socketRef = useRef(null);

  useEffect(() => {
    let closed = false;
    let retry = null;

    const connect = () => {
      const socket = new WebSocket(wsUrl());
      socketRef.current = socket;

      socket.onopen = () => setConnected(true);
      socket.onclose = (event) => {
        setConnected(false);
        if (!closed && event.code !== 4401) retry = setTimeout(connect, 2000);
      };
      socket.onmessage = (event) => {
        let msg;
        try {
          msg = JSON.parse(event.data);
        } catch {
          return;
        }
        const { type, data } = msg;
        if (type === "hello") {
          if (data.telemetry) setTelemetry(data.telemetry);
          if (data.lastSeenAt) setLastSeenAt(new Date(data.lastSeenAt).getTime());
          setLog(data.log || []);
        } else if (type === "telemetry") {
          setTelemetry(data);
          setLastSeenAt(Date.now());
          if (data.fix && Number.isFinite(data.lat) && Number.isFinite(data.lon) && (data.lat !== 0 || data.lon !== 0)) {
            const point = [data.lat, data.lon];
            setTrail((t) => {
              if (t.length && metersBetween(t[t.length - 1], point) < TRAIL_MIN_STEP_M) return t;
              return [...t.slice(-TRAIL_MAX + 1), point];
            });
          }
        } else if (type === "log") {
          setLog((l) => [data, ...l].slice(0, 100));
        } else if (type === "mission") {
          setMissionEvent({ ...data, seenAt: Date.now() });
        } else if (type === "error") {
          setLastError(data.message);
        }
      };
    };

    connect();
    const tick = setInterval(() => setNow(Date.now()), 1000);

    return () => {
      closed = true;
      clearTimeout(retry);
      clearInterval(tick);
      socketRef.current?.close();
    };
  }, []);

  // Returns false when the socket is not open.
  const send = useCallback((command, args = {}) => {
    const socket = socketRef.current;
    if (!socket || socket.readyState !== WebSocket.OPEN) return false;
    socket.send(JSON.stringify({ type: "control", command, ...args }));
    return true;
  }, []);

  // Keep the trail across page reloads.
  useEffect(() => {
    try {
      localStorage.setItem(TRAIL_KEY, JSON.stringify(trail));
    } catch {
      /* storage blocked: trail just won't survive reload */
    }
  }, [trail]);

  const online = Boolean(lastSeenAt) && now - lastSeenAt < ONLINE_TIMEOUT_MS;

  return (
    <BoatContext.Provider
      value={{
        connected,
        online,
        telemetry,
        lastSeenAt,
        secondsAgo: lastSeenAt ? Math.round((now - lastSeenAt) / 1000) : null,
        log,
        trail,
        clearTrail: () => setTrail([]),
        missionEvent,
        lastError,
        clearError: () => setLastError(null),
        send,
      }}
    >
      {children}
    </BoatContext.Provider>
  );
}

// eslint-disable-next-line react-refresh/only-export-components
export const useBoat = () => useContext(BoatContext);
