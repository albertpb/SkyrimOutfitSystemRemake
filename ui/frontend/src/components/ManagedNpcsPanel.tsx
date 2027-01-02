import { useEffect, useMemo, useState } from "react";
import { useChannel, useSend } from "@magelight/react";
import { Search, Trash2, Users } from "lucide-react";
import { ConfirmRemovalModal } from "./ConfirmRemovalModal";
import { OrnamentalCorners } from "./OrnamentalCorners";
import { PreviewArrows } from "./PreviewArrows";
import type { NearbyNpc } from "./AddNpcsPanel";
import { SkyrimSelect, type SkyrimSelectOption } from "./SkyrimSelect";

export interface OutfitAssignment { outfit: string; variant: string; }

export const assignmentKeys = [
  "global", "combat",
  "world", "worldSnow", "worldRain",
  "town", "townSnow", "townRain",
  "cities", "citiesSnow", "citiesRain",
  "dungeons", "dungeonsSnow", "dungeonsRain"
] as const;
type AssignmentKey = typeof assignmentKeys[number];

export interface ManagedNpc extends Record<AssignmentKey, OutfitAssignment> {
  formId: string;
  baseId: string;
  plugin?: string;
  /** false while the plugin that provides the NPC is not loaded. */
  available?: boolean;
  name: string;
  enabled: boolean;
}

type LocationKey = "world" | "town" | "cities" | "dungeons";
type WeatherSuffix = "" | "Snow" | "Rain";

const weatherTabs: Array<{ suffix: WeatherSuffix; label: string; hint?: string }> = [
  { suffix: "", label: "Any weather" },
  { suffix: "Snow", label: "Snow", hint: "Worn outdoors while it snows. None keeps the outfit from Any weather." },
  { suffix: "Rain", label: "Rain", hint: "Worn outdoors while it rains. None keeps the outfit from Any weather." }
];

const locationFields: Array<{ key: LocationKey; label: string }> = [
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
  const [weather, setWeather] = useState<WeatherSuffix>("");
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

  const assignmentField = (key: AssignmentKey, label: string) => {
    const assignment = selectedNpc?.[key];
    const selectedValue = assignment?.outfit ? JSON.stringify({ outfit: assignment.outfit, variant: assignment.variant }) : "";
    const validValue = outfitOptions.some((option) => option.value === selectedValue) ? selectedValue : "";
    return <div className="managed-world-field" key={key}><span>{label}</span><SkyrimSelect options={outfitOptions} value={validValue} placeholder="Select an outfit" searchable searchPlaceholder="Search outfits..." onChange={(value) => updateNpc({ [key]: parseAssignment(value) })} /></div>;
  };

  const weatherHint = weatherTabs.find(({ suffix }) => suffix === weather)?.hint;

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
              <span className="npc-remove-button tooltip tooltip-left" role="button" aria-label={`Remove ${npc.name}`} data-tip="Remove NPC" onClick={(event) => { event.stopPropagation(); setPendingRemoval(npc); }}><Trash2 size={18} /></span>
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
          <h2 className="managed-location-heading">Always</h2>
          {assignmentField("global", "Global")}
          <p className="managed-field-hint">Worn over every other outfit. Its items replace those in the same slots.</p>
          <h2 className="managed-location-heading">By Locations</h2>
          <div className="managed-weather-tabs" role="tablist" aria-label="Weather">
            {weatherTabs.map(({ suffix, label }) => {
              const assigned = suffix !== "" && locationFields.some(({ key }) => selectedNpc[`${key}${suffix}`]?.outfit);
              return <button key={label} type="button" role="tab" aria-selected={weather === suffix} className={weather === suffix ? "selected" : ""} onClick={() => setWeather(suffix)}>{label}{assigned && <i className="tooltip tooltip-top" data-tip="Has outfits assigned" />}</button>;
            })}
          </div>
          {locationFields.map(({ key, label }) => assignmentField(`${key}${weather}`, label))}
          {weatherHint && <p className="managed-field-hint">{weatherHint}</p>}
          <h2 className="managed-location-heading">By Behaviour</h2>
          {assignmentField("combat", "Combat")}
        </div>}
      </section>
    </div>

    {pendingRemoval && <ConfirmRemovalModal title="Remove NPC" onConfirm={removeNpc} onClose={() => setPendingRemoval(null)}><p>Remove <strong>{pendingRemoval.name}</strong> from Managed NPCs?</p></ConfirmRemovalModal>}
  </>;
}
