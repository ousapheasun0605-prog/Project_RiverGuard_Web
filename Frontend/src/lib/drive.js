import { useEffect, useState } from "react";

// toLR: arrow-button mixing (DPad.jsx, no longer used on the Control page).
const TURN = 0.7;

// Pressed directions (f / b / l / r) + power % -> left / right motor %.
export const toLR = (dirs, power) => {
  const y = (dirs.has("f") ? 1 : 0) - (dirs.has("b") ? 1 : 0);
  const x = (dirs.has("r") ? TURN : 0) - (dirs.has("l") ? TURN : 0);
  const l = Math.max(-1, Math.min(1, y + x));
  const r = Math.max(-1, Math.min(1, y - x));
  return [Math.round(l * power), Math.round(r * power)];
};

// Phone (or small tablet) in landscape.
export const LANDSCAPE_QUERY = "(orientation: landscape) and (max-height: 540px) and (pointer: coarse)";

export function useMediaQuery(query) {
  const get = () => typeof window !== "undefined" && window.matchMedia(query).matches;
  const [match, setMatch] = useState(get);
  useEffect(() => {
    const mq = window.matchMedia(query);
    const on = () => setMatch(mq.matches);
    on();
    mq.addEventListener("change", on);
    return () => mq.removeEventListener("change", on);
  }, [query]);
  return match;
}
