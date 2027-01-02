import { useEscapeToClose } from "./useEscapeToClose";

export function HelpModal({ onClose }: { onClose: () => void }) {
  useEscapeToClose(onClose);

  return <div className="modal-backdrop" role="presentation" onMouseDown={(event) => { if (event.target === event.currentTarget) onClose(); }}>
    <section className="outfit-modal help-modal" role="dialog" aria-modal="true" aria-labelledby="help-title">
      <header className="modal-header"><h2 id="help-title">How to use</h2></header>
      <ol>
        <li>In <strong>Outfits</strong>, press <strong>+</strong> next to the outfit selector to create an outfit, or select one you have.</li>
        <li>Select a plugin and double-click its items to add them to the outfit.</li>
        <li>In <strong>Add NPCs</strong>, add yourself (Player) or characters near you.</li>
        <li>In <strong>Managed NPCs</strong>, choose the outfit of each one. <strong>World</strong> is used when the situation has no outfit of its own.</li>
      </ol>
      <p>To try an item on by hovering it, turn on the hover preview in <strong>Options</strong>. The preview in Outfits uses a generic body; your own character is shown in Add NPCs and Managed NPCs.</p>
      <p>Your real gear stays equipped. Slots that the outfit does not cover look empty.</p>
      <div className="modal-actions"><button className="modal-confirm" onClick={onClose}>Close</button></div>
    </section>
  </div>;
}
