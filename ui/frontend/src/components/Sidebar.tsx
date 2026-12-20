import type { Screen } from "./types";
import { Settings, Shirt, UserPlus, Users, X } from "lucide-react";

const navigation = [
  { id: "wardrobes" as Screen, label: "Wardrobes", icon: Shirt },
  { id: "add-npcs" as Screen, label: "Add NPCs", icon: UserPlus },
  { id: "managed-npcs" as Screen, label: "Managed NPCs", icon: Users },
  { id: "options" as Screen, label: "Options", icon: Settings }
];

export function Sidebar({ screen, onScreenChange, onClose }: { screen: Screen; onScreenChange: (screen: Screen) => void; onClose: () => void }) {
  return (
    <aside className="ornate-panel flex min-h-0 flex-col border-r border-gold/60 bg-ink/95 p-4">
      <nav className="menu gap-3 p-0 pt-4 text-[1.74rem]" aria-label="Main navigation">
        {navigation.map((entry) => (
          <li key={entry.id}>
            <button className={`nav-button ${screen === entry.id ? "nav-button-active" : ""}`} onClick={() => onScreenChange(entry.id)}>
              <entry.icon aria-hidden="true" size={28} strokeWidth={1.8} />
              <span>{entry.label}</span>
            </button>
          </li>
        ))}
      </nav>
      <div className="dragon-mark mt-10 flex-1" aria-hidden="true">S</div>
      <button className="ornate-button mt-auto flex items-center justify-center gap-3 text-[1.62rem]" onClick={onClose}><X size={22} /> Close</button>
    </aside>
  );
}
