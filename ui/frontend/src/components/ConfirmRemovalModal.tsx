import type { ReactNode } from "react";
import { Trash2 } from "lucide-react";
import { useEscapeToClose } from "./useEscapeToClose";

export function ConfirmRemovalModal({ title, children, confirm, onConfirm, onClose }: { title: string; children: ReactNode; confirm?: ReactNode; onConfirm: () => void; onClose: () => void }) {
  useEscapeToClose(onClose);

  return <div className="modal-backdrop" role="presentation" onMouseDown={(event) => { if (event.target === event.currentTarget) onClose(); }}>
    <section className="outfit-modal confirm-removal-modal" role="dialog" aria-modal="true" aria-labelledby="confirm-removal-title">
      <header className="modal-header"><h2 id="confirm-removal-title">{title}</h2></header>
      {children}
      <div className="modal-actions"><button className="ornate-button" onClick={onClose}>Cancel</button><button className="modal-confirm confirm-removal-button" onClick={onConfirm}>{confirm ?? <><Trash2 size={18} /> Remove</>}</button></div>
    </section>
  </div>;
}
