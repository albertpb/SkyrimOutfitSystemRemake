import { useEffect, useState, type FormEvent } from "react";
import { useSend } from "@magelight/react";
import { X } from "lucide-react";

interface TextInputModalProps {
  title: string;
  label: string;
  placeholder?: string;
  confirmLabel?: string;
  onConfirm: (value: string) => void;
  onClose: () => void;
}

export function TextInputModal({ title, label, placeholder, confirmLabel = "Confirm", onConfirm, onClose }: TextInputModalProps) {
  const send = useSend();
  const [value, setValue] = useState("");

  useEffect(() => {
    send("__escapecapture", "1");
    const handleEscape = (event: KeyboardEvent) => {
      if (event.key !== "Escape") return;
      event.preventDefault();
      event.stopImmediatePropagation();
      onClose();
    };
    window.addEventListener("keydown", handleEscape, true);
    return () => {
      window.removeEventListener("keydown", handleEscape, true);
      send("__escapecapture", "0");
    };
  }, [onClose, send]);

  const submit = (event: FormEvent) => {
    event.preventDefault();
    const name = value.trim();
    if (name) onConfirm(name);
  };

  return (
    <div className="modal-backdrop" role="presentation">
      <section className="outfit-modal" role="dialog" aria-modal="true" aria-labelledby="outfit-modal-title">
        <header className="modal-header">
          <h2 id="outfit-modal-title">{title}</h2>
          <button className="icon-button" type="button" aria-label="Close modal" title="Close" onClick={onClose}><X /></button>
        </header>
        <form onSubmit={submit}>
          <label className="modal-field">
            <span>{label}</span>
            <input autoFocus maxLength={64} value={value} placeholder={placeholder} onChange={(event) => setValue(event.target.value)} />
          </label>
          <footer className="modal-actions">
            <button className="ornate-button" type="button" onClick={onClose}>Close</button>
            <button className="modal-confirm" type="submit" disabled={!value.trim()}>{confirmLabel}</button>
          </footer>
        </form>
      </section>
    </div>
  );
}
