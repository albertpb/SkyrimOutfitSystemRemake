import { useEffect, useState } from "react";
import { useChannel, useSend } from "@magelight/react";
import { Download } from "lucide-react";
import { ConfirmRemovalModal } from "./ConfirmRemovalModal";

interface LegacyState {
  status: "none" | "ready" | "unreadable" | "failed" | "imported";
  outfits?: number;
  existingOutfits?: number;
  skippedOutfits?: number;
  characters?: number;
  movedCharacters?: number;
  existingCharacters?: number;
  skippedCharacters?: number;
  /** The copy of outfits.json made before the import. */
  backup?: string;
}

const count = (amount: number, singular: string) => `${amount} ${singular}${amount === 1 ? "" : "s"}`;

function leftOut(state: LegacyState) {
  return [
    state.existingOutfits && `${count(state.existingOutfits, "outfit")} already here`,
    state.skippedOutfits && `${count(state.skippedOutfits, "outfit")} over the limit of 500`,
    state.existingCharacters && `${count(state.existingCharacters, "character")} already managed`,
    state.skippedCharacters && `${count(state.skippedCharacters, "character")} not found`
  ].filter(Boolean).join(", ");
}

/** Shown only when the original mod's export file exists. */
export function LegacyImport() {
  const send = useSend();
  const state = useChannel<LegacyState>("legacy:state", { status: "none" });
  const [confirming, setConfirming] = useState(false);

  useEffect(() => send("legacy:request"), [send]);

  if (state.status === "none") return null;
  const found = `${count(state.outfits ?? 0, "outfit")} and ${count(state.characters ?? 0, "character")}`;
  const ignored = leftOut(state);
  const nothingNew = state.status === "ready" && !state.outfits && !state.characters;
  const message = {
    ready: nothingNew ? "Everything in the exported file is already here." : `Found ${found} to import.`,
    imported: `Imported ${found}.`,
    unreadable: "OutfitSystemData.json was found, but it could not be read. Export it again from the original mod.",
    failed: "Nothing was imported, because outfits.json could not be backed up or saved."
  }[state.status];

  return <section className="legacy-import">
    <h2>Skyrim Outfit System</h2>
    <p>{message}{ignored && ` Left out: ${ignored}.`}</p>
    {state.backup && <p>Your previous outfits were saved as <strong>{state.backup}</strong>, next to outfits.json.</p>}
    {!!state.skippedCharacters && <p>Followers may only be found while they are near you. You can import again later: only what is missing is added.</p>}
    {!!state.movedCharacters && <p>Your load order has changed since the export. Check the outfits of the imported characters in Managed NPCs.</p>}
    {state.status === "ready" && !nothingNew && <button className="ornate-button" onClick={() => setConfirming(true)}><Download size={20} /> Import from Skyrim Outfit System</button>}
    {confirming && <ConfirmRemovalModal title="Import outfits" confirm={<><Download size={18} /> Import</>} onConfirm={() => { setConfirming(false); send("legacy:import"); }} onClose={() => setConfirming(false)}>
      <p>Import <strong>{found}</strong>? Your own outfits and characters stay as they are, and outfits.json is backed up first.</p>
    </ConfirmRemovalModal>}
  </section>;
}
