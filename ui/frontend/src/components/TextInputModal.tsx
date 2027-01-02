import { useState, type FormEvent } from "react";
import { X } from "lucide-react";
import { useEscapeToClose } from "./useEscapeToClose";

interface TextInputModalProps {
  title: string;
  label: string;
  placeholder?: string;
  confirmLabel?: string;
  initialValue?: string;
  /** Names that are already in use. */
  takenNames?: string[];
  onConfirm: (value: string) => void;
  onClose: () => void;
}

export function TextInputModal({ title, label, placeholder, confirmLabel = "Confirm", initialValue = "", takenNames = [], onConfirm, onClose }: TextInputModalProps) {
  const [value, setValue] = useState(initialValue);
  const name = value.trim();
  // The plugin drops names over 64 bytes, and accented letters take more than one.
  const error = takenNames.includes(name) ? "This name is already in use." : new TextEncoder().encode(name).length > 64 ? "This name is too long." : "";

  useEscapeToClose(onClose);

  const submit = (event: FormEvent) => {
    event.preventDefault();
    if (name && !error) onConfirm(name);
  };

  return (
    <div className="modal-backdrop" role="presentation">
      <section className="outfit-modal" role="dialog" aria-modal="true" aria-labelledby="outfit-modal-title">
        <header className="modal-header">
          <h2 id="outfit-modal-title">{title}</h2>
          <button className="icon-button tooltip tooltip-left" type="button" aria-label="Close modal" data-tip="Close" onClick={onClose}><X /></button>
        </header>
        <form onSubmit={submit}>
          <label className="modal-field">
            <span>{label}</span>
            <input autoFocus maxLength={64} value={value} placeholder={placeholder} onFocus={(event) => event.target.select()} onChange={(event) => setValue(event.target.value)} />
            {error && <small className="modal-error" role="alert">{error}</small>}
          </label>
          <footer className="modal-actions">
            <button className="ornate-button" type="button" onClick={onClose}>Close</button>
            <button className="modal-confirm" type="submit" disabled={!name || Boolean(error)}>{confirmLabel}</button>
          </footer>
        </form>
      </section>
    </div>
  );
}
