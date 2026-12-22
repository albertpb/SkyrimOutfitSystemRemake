import { useEffect, useMemo, useState } from "react";
import { useChannel, useSend } from "@magelight/react";
import { Search, Trash2, Users } from "lucide-react";
import { OrnamentalCorners } from "./OrnamentalCorners";
import { PreviewArrows } from "./PreviewArrows";
import type { NearbyNpc } from "./AddNpcsPanel";
import { SkyrimSelect, type SkyrimSelectOption } from "./SkyrimSelect";

export interface ManagedNpc {
  formId: string;
  baseId: string;
  plugin?: string;
  /** false while the plugin that provides the NPC is not loaded. */
  available?: boolean;
  name: string;
  enabled: boolean;
  world: { outfit: string; variant: string };
  town: { outfit: string; variant: string };
  cities: { outfit: string; variant: string };
  dungeons: { outfit: string; variant: string };
  combat: { outfit: string; variant: string };
}

type OutfitAssignment = ManagedNpc["world"];
type AssignmentKey = "world" | "town" | "cities" | "dungeons" | "combat";
const assignmentFields: Array<{ key: AssignmentKey; label: string }> = [
  { key: "world", label: "World" },
  { key: "town", label: "Town" },
  { key: "cities", label: "Cities" },
  { key: "dungeons", label: "Dungeons" }
];

// An empty value clears the assignment.
const noOutfit: SkyrimSelectOption = { value: "", label: "None" };
const parseAssignment = (value: string): OutfitAssignment => value ? JSON.parse(value) : { outfit: "", variant: "" };

export interface ManagedOutfit {
  name: string;
  variants: string[];
}

export function ManagedNpcsPanel({ npcs, nearbyNpcs, outfits }: { npcs: ManagedNpc[]; nearbyNpcs: NearbyNpc[]; outfits: ManagedOutfit[] }) {
  const send = useSend();
  const preview = useChannel<{ state: string; imageUrl?: string }>("npcs:preview-state", { state: "idle" });
  const [query, setQuery] = useState("");
  const [selectedId, setSelectedId] = useState("");
  const [pendingRemoval, setPendingRemoval] = useState<ManagedNpc | null>(null);
  const visibleNpcs = useMemo(() => npcs.filter((npc) => npc.name.toLocaleLowerCase().includes(query.toLocaleLowerCase())), [npcs, query]);
  const selectedNpc = npcs.find((npc) => npc.formId === selectedId) ?? npcs[0];
  const selectedNearbyNpc = selectedNpc ? nearbyNpcs.find((npc) => npc.formId === selectedNpc.formId) : undefined;
  const outfitOptions = useMemo<SkyrimSelectOption[]>(() => [noOutfit, ...outfits.flatMap((outfit) => {
    const variants = outfit.variants.length ? outfit.variants : ["Default"];
    if (variants.length === 1) return [{ value: JSON.stringify({ outfit: outfit.name, variant: variants[0] }), label: outfit.name }];
    return [
      { value: `group:${outfit.name}`, label: outfit.name, disabled: true },
      ...variants.map((variant) => ({ value: JSON.stringify({ outfit: outfit.name, variant }), label: `${outfit.name} - ${variant}`, indent: true }))
    ];
  })], [outfits]);

  useEffect(() => {
    if (npcs.length && !npcs.some((npc) => npc.formId === selectedId)) setSelectedId(npcs[0].formId);
    if (!npcs.length) setSelectedId("");
  }, [npcs, selectedId]);

  useEffect(() => {
    if (!selectedNpc) return;
    send("npcs:preview-open", { formId: selectedNpc.formId });
    return () => send("npcs:preview-close");
  }, [selectedNpc?.formId, send]);

  // The plugin updates the picture as soon as it dresses the NPC; these only matter for models that the game still had
  // to load.
  const selectedSettings = JSON.stringify(selectedNpc);
  useEffect(() => {
    const timers = [250, 1000].map((delay) => window.setTimeout(() => send("npcs:preview-refresh"), delay));
    return () => timers.forEach((timer) => window.clearTimeout(timer));
  }, [selectedSettings, send]);

  const removeNpc = () => {
    if (!pendingRemoval) return;
    send("npcs:remove", { formId: pendingRemoval.formId });
    setPendingRemoval(null);
  };

  const updateNpc = (changes: Partial<Pick<ManagedNpc, "enabled" | AssignmentKey>>) => {
    if (selectedNpc) send("npcs:update", { formId: selectedNpc.formId, ...changes });
  };

  return <>
    <div className="npc-panel-grid h-full min-h-0 gap-3 p-3">
      <section className="ornamental-panel npc-list-panel flex min-h-0 flex-col p-4">
        <OrnamentalCorners />
        <header className="managed-npc-header"><h1><Users size={26} /> Managed NPCs</h1><p>Characters managed by the outfit system.</p></header>
        <label className="search-box mb-4 flex items-center gap-3"><Search size={20} /><input placeholder="Search managed NPCs..." value={query} onChange={(event) => setQuery(event.target.value)} /></label>
        <div className="min-h-0 flex-1 overflow-y-auto pr-1">
          {visibleNpcs.length ? visibleNpcs.map((npc) => {
            const nearby = nearbyNpcs.find((candidate) => candidate.formId === npc.formId);
            return <button className={`npc-list-item ${npc.formId === selectedNpc?.formId ? "selected" : ""}`} key={npc.formId} onClick={() => setSelectedId(npc.formId)}>
              <span className="npc-portrait npc-portrait-compact"><Users size={22} /></span>
              <span className="min-w-0 flex-1 text-left"><strong className="block truncate">{npc.name}</strong><small className="block truncate">{nearby ? `${nearby.distance.toFixed(1)} m away` : npc.available === false ? `Unavailable · ${npc.plugin}` : "Managed NPC"}</small></span>
              <span className="npc-remove-button" role="button" aria-label={`Remove ${npc.name}`} title={`Remove ${npc.name}`} onClick={(event) => { event.stopPropagation(); setPendingRemoval(npc); }}><Trash2 size={18} /></span>
            </button>;
          }) : <p className="empty-state">No managed NPCs found.</p>}
        </div>
      </section>

      <section className="ornamental-panel npc-preview-panel relative flex min-h-0 items-center justify-center p-4">
        <OrnamentalCorners />
        {preview.imageUrl ? <img className="npc-preview-image" src={preview.imageUrl} alt={`${selectedNpc?.name ?? "NPC"} preview`} /> : <div className="npc-preview-empty"><Users size={58} /><span>{selectedNpc ? "Preview unavailable while this NPC is not loaded." : "Select a managed NPC to inspect."}</span></div>}
        {selectedNpc && <p className="npc-preview-caption">{selectedNearbyNpc?.name ?? selectedNpc.name}</p>}
        {preview.imageUrl && <PreviewArrows onOrbit={(dx) => send("npcs:preview-orbit", { dx, dy: 0 })} />}
      </section>

      <section className="ornamental-panel managed-npc-settings-panel min-h-0 p-5">
        <OrnamentalCorners />
        {selectedNpc && <div className="managed-npc-settings">
          <label className="managed-enabled"><input className="checkbox checkbox-warning" type="checkbox" checked={selectedNpc.enabled ?? true} onChange={(event) => updateNpc({ enabled: event.target.checked })} /><span>Enabled</span></label>
          <h2 className="managed-location-heading">By Locations</h2>
          {assignmentFields.map(({ key, label }) => {
            const assignment = selectedNpc[key];
            const selectedValue = assignment?.outfit ? JSON.stringify(assignment) : "";
            const validValue = outfitOptions.some((option) => option.value === selectedValue) ? selectedValue : "";
            return <div className="managed-world-field" key={key}><span>{label}</span><SkyrimSelect options={outfitOptions} value={validValue} placeholder="Select an outfit" onChange={(value) => updateNpc({ [key]: parseAssignment(value) })} /></div>;
          })}
          <h2 className="managed-location-heading">By Behaviour</h2>
          <div className="managed-world-field"><span>Combat</span><SkyrimSelect options={outfitOptions} value={selectedNpc.combat?.outfit && outfitOptions.some((option) => option.value === JSON.stringify(selectedNpc.combat)) ? JSON.stringify(selectedNpc.combat) : ""} placeholder="Select an outfit" onChange={(value) => updateNpc({ combat: parseAssignment(value) })} /></div>
        </div>}
      </section>
    </div>

    {pendingRemoval && <div className="modal-backdrop" role="presentation" onMouseDown={(event) => { if (event.target === event.currentTarget) setPendingRemoval(null); }}>
      <section className="outfit-modal npc-confirm-modal" role="dialog" aria-modal="true" aria-labelledby="remove-npc-title">
        <header className="modal-header"><h2 id="remove-npc-title">Remove NPC</h2></header>
        <p>Remove <strong>{pendingRemoval.name}</strong> from Managed NPCs?</p>
        <div className="modal-actions"><button className="ornate-button" onClick={() => setPendingRemoval(null)}>Cancel</button><button className="modal-confirm npc-remove-confirm" onClick={removeNpc}><Trash2 size={18} /> Remove</button></div>
      </section>
    </div>}
  </>;
}
