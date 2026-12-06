import { useEffect } from "react";
import { Maximize, OctagonX } from "lucide-react";
import Joystick from "./Joystick";

// Full-screen game-controller layout for a phone held sideways.
// One big joystick (left thumb): push up = forward, sideways = turn, both = curve.
// Letting go stops the boat (Joystick sends stop on release).
export default function GamePad({ onDrive, onRelease, onStop, disabled, power, setPower, status }) {
  // Hide the top bar behind the controller (it would make the phone's page wider) and stop page scroll.
  useEffect(() => {
    document.body.classList.add("gamepad-open");
    return () => document.body.classList.remove("gamepad-open");
  }, []);

  const canFull = typeof document !== "undefined" && document.documentElement.requestFullscreen;
  const goFull = () => {
    if (document.fullscreenElement) document.exitFullscreen?.();
    else document.documentElement.requestFullscreen?.().catch(() => {});
  };

  return (
    <div className={`gamepad ${disabled ? "disabled" : ""}`}>
      <div className="gp-stick">
        <Joystick className="gp-joystick" onDrive={onDrive} onRelease={onRelease} disabled={disabled} power={power} />
      </div>

      <div className="gp-mid">
        <div className="gp-status">{status}</div>
        <button type="button" className="gp-stop" onClick={onStop}>
          <OctagonX size={30} /> STOP
        </button>
        <label className="gp-power">
          <span>Power <strong>{power}%</strong></span>
          <input type="range" min={10} max={100} step={5} value={power} onChange={(e) => setPower(Number(e.target.value))} />
        </label>
        {canFull && (
          <button type="button" className="gp-full" onClick={goFull}>
            <Maximize size={14} /> Full screen
          </button>
        )}
      </div>
    </div>
  );
}
