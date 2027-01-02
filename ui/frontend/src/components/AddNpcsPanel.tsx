import { useEffect, useMemo, useState } from "react";
import { useChannel, useSend } from "@magelight/react";
import { Activity, Crosshair, Heart, MapPin, RefreshCw, Search, Shield, Sparkles, Sword, UserPlus, Users, Zap } from "lucide-react";
import { OrnamentalCorners } from "./OrnamentalCorners";
import { PreviewArrows } from "./PreviewArrows";
import { SkyrimSelect } from "./SkyrimSelect";

export interface NearbyNpc {
  formId: string;
  baseId?: string;
  name: string;
  title?: string;
  distance: number;
  imageUrl?: string;
  previewUrl?: string;
  description?: string;
  race?: string;
  gender?: string;
  level?: number;
  className?: string;
  faction?: string;
  health?: { current: number; maximum: number };
  stamina?: { current: number; maximum: number };
  magicka?: { current: number; maximum: number };
  skills?: Array<{ name: string; value: number }>;
  equipment?: Array<{ name: string; imageUrl?: string }>;
}

const formatId = (id?: string) => id ? `0x${id.replace(/^0x/i, "").padStart(8, "0").toUpperCase()}` : "Unknown";
const identity = (npc: NearbyNpc) => npc.formId;

function Attribute({ icon, label, value, color }: { icon: React.ReactNode; label: string; value?: { current: number; maximum: number }; color: string }) {
  const percentage = value && value.maximum > 0 ? Math.min(100, value.current / value.maximum * 100) : 0;
  return <div className="npc-attribute"><div className="npc-attribute-label">{icon}<span>{label}</span><strong>{value ? `${value.current} / ${value.maximum}` : "--"}</strong></div><div className="npc-meter"><span style={{ width: `${percentage}%`, backgroundColor: color }} /></div></div>;
}

export function AddNpcsPanel({ radius, onRadiusChange, npcs, managedNpcIds }: { radius: number; onRadiusChange: (radius: number) => void; npcs: NearbyNpc[]; managedNpcIds: string[] }) {
  const send = useSend();
  const npcPreview = useChannel<{ state: string; imageUrl?: string }>("npcs:preview-state", { state: "idle" });
  const portrait = useChannel<{ formId: string; imageUrl: string } | null>("npcs:portrait", null);
  const [query, setQuery] = useState("");
  const [selectedId, setSelectedId] = useState("");
  const [addedIds, setAddedIds] = useState<Set<string>>(() => new Set());
  const [portraits, setPortraits] = useState<Map<string, string>>(() => new Map());
  const selectedNpc = useMemo(() => npcs.find((npc) => identity(npc) === selectedId) ?? npcs[0], [npcs, selectedId]);
  const visibleNpcs = useMemo(() => npcs.filter((npc) => `${npc.name} ${npc.title ?? ""}`.toLocaleLowerCase().includes(query.toLocaleLowerCase())), [npcs, query]);

  useEffect(() => {
    if (npcs.length && !npcs.some((npc) => identity(npc) === selectedId)) setSelectedId(identity(npcs[0]));
  }, [npcs, selectedId]);

  useEffect(() => setPortraits(new Map()), [npcs]);

  useEffect(() => setAddedIds(new Set(managedNpcIds)), [managedNpcIds]);

  useEffect(() => {
    if (!portrait) return;
    setPortraits((current) => new Map(current).set(portrait.formId, portrait.imageUrl));
  }, [portrait]);

  useEffect(() => {
    if (!selectedNpc) return;
    send("npcs:preview-open", { formId: selectedNpc.formId });
    return () => send("npcs:preview-close");
  }, [selectedNpc?.formId, send]);

  const previewFailed = npcPreview.state === "ended" || npcPreview.state === "unavailable";
  const refresh = () => send("npcs:request", { radius });
  const addSelectedNpc = () => {
    if (!selectedNpc) return;
    setAddedIds((current) => new Set(current).add(identity(selectedNpc)));
    send("npcs:add", { formId: selectedNpc.formId });
  };

  return <div className="npc-panel-grid h-full min-h-0 gap-3 p-3">
    <section className="ornamental-panel npc-list-panel flex min-h-0 flex-col p-4">
      <OrnamentalCorners />
      <header className="npc-panel-header"><div className="npc-panel-title-row"><h1><Crosshair size={26} /> Nearby NPCs</h1><button className="npc-refresh-button tooltip tooltip-left" data-tip="Refresh nearby NPCs" onClick={refresh}><RefreshCw size={16} /> Refresh</button></div><div className="npc-panel-meta-row"><p>NPCs detected around the player.</p><div className="npc-radius"><span>Radius</span><SkyrimSelect options={["15 m", "30 m", "60 m"]} value={`${radius} m`} onChange={(value) => onRadiusChange(Number.parseInt(value, 10))} /></div></div></header>
      <label className="search-box mb-4 flex items-center gap-3"><Search size={20} /><input placeholder="Search nearby NPCs..." value={query} onChange={(event) => setQuery(event.target.value)} /></label>
      <div className="min-h-0 flex-1 overflow-y-auto pr-1">
        {visibleNpcs.length ? visibleNpcs.map((npc) => <button className={`npc-list-item ${identity(npc) === identity(selectedNpc ?? npc) ? "selected" : ""}`} key={identity(npc)} onClick={() => setSelectedId(identity(npc))}>
          <NpcPortrait npc={npc} imageUrl={portraits.get(identity(npc))} compact />
          <span className="min-w-0 flex-1 text-left"><strong className="block truncate">{npc.name}</strong><small className="block truncate">{npc.title ?? "NPC"}</small></span><em>{npc.distance.toFixed(1)} m</em>
        </button>) : <p className="empty-state">No NPCs were found within this radius.</p>}
      </div>
    </section>

    <section className="ornamental-panel npc-preview-panel relative flex min-h-0 items-center justify-center p-4">
      <OrnamentalCorners />
      {npcPreview.imageUrl ? <img className="npc-preview-image" src={npcPreview.imageUrl} alt={`${selectedNpc?.name ?? "NPC"} preview`} /> : <div className="npc-preview-empty"><Users size={58} /><span>{selectedNpc ? previewFailed ? "Preview unavailable: this character is no longer loaded nearby. Refresh the list." : "Preparing character preview..." : "Select a nearby NPC to inspect."}</span></div>}
      {selectedNpc && <p className="npc-preview-caption">{selectedNpc.name}</p>}
      {npcPreview.imageUrl && <PreviewArrows onOrbit={(dx) => send("npcs:preview-orbit", { dx, dy: 0 })} />}
    </section>

    <section className="ornamental-panel npc-details-panel min-h-0 p-5">
      <OrnamentalCorners />
      {selectedNpc ? <>
        <header className="npc-details-heading"><NpcPortrait npc={selectedNpc} imageUrl={portraits.get(identity(selectedNpc))} /><div><h2>{selectedNpc.name}</h2><p>Form ID: {formatId(selectedNpc.formId)} <span /> Base ID: {formatId(selectedNpc.baseId)}</p></div></header>
        <p className="npc-description">{selectedNpc.description ?? "No biography is available for this character."}</p>
        <div className="npc-attributes"><Attribute icon={<Heart size={19} />} label="Health" value={selectedNpc.health} color="#c74840" /><Attribute icon={<Zap size={19} />} label="Stamina" value={selectedNpc.stamina} color="#5ca466" /><Attribute icon={<Sparkles size={19} />} label="Magicka" value={selectedNpc.magicka} color="#4e91cf" /></div>
        <div className="npc-facts">
          <Fact icon={<Users />} label="Race" value={selectedNpc.race} /><Fact icon={<UserPlus />} label="Gender" value={selectedNpc.gender} /><Fact icon={<Sword />} label="Level" value={selectedNpc.level?.toString()} /><Fact icon={<Shield />} label="Class" value={selectedNpc.className} /><Fact icon={<MapPin />} label="Faction" value={selectedNpc.faction} />
        </div>
        <div className="npc-info-grid"><section><h3><Activity /> Stats</h3><dl>{selectedNpc.skills?.length ? selectedNpc.skills.map((skill) => <div key={skill.name}><dt>{skill.name}</dt><dd>{skill.value}</dd></div>) : <p>No skill data available.</p>}</dl></section><section><h3><Sword /> Equipment</h3><ul>{selectedNpc.equipment?.length ? selectedNpc.equipment.map((item) => <li key={item.name}>{item.imageUrl ? <img src={item.imageUrl} alt="" /> : <Shield size={20} />}<span>{item.name}</span></li>) : <p>No equipment data available.</p>}</ul></section></div>
        <footer className="npc-actions"><button className="npc-add-button" onClick={addSelectedNpc} disabled={addedIds.has(identity(selectedNpc))}><UserPlus size={21} />{addedIds.has(identity(selectedNpc)) ? "Added to Managed NPCs" : "Add to Managed NPCs"}</button></footer>
      </> : <div className="npc-no-selection"><Users size={52} /><h2>No NPC selected</h2><p>Refresh the scan to find characters around the player.</p></div>}
    </section>
  </div>;
}

function NpcPortrait({ npc, imageUrl, compact = false }: { npc: NearbyNpc; imageUrl?: string; compact?: boolean }) {
  return <span className={`npc-portrait ${compact ? "npc-portrait-compact" : ""}`}>{imageUrl ?? npc.imageUrl ? <img src={imageUrl ?? npc.imageUrl} alt="" /> : <Users size={compact ? 22 : 28} />}</span>;
}

function Fact({ icon, label, value }: { icon: React.ReactNode; label: string; value?: string }) {
  return <div>{icon}<small>{label}</small><strong>{value ?? "Unknown"}</strong></div>;
}
