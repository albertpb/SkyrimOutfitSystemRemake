import { useEffect, useRef, useState, type KeyboardEvent } from "react";
import { Check, ChevronDown, Search } from "lucide-react";

interface SkyrimSelectProps {
  options: string[];
  initialValue?: string;
  value?: string;
  placeholder?: string;
  searchable?: boolean;
  searchPlaceholder?: string;
  onChange?: (value: string) => void;
}

export function SkyrimSelect({ options, initialValue, value: controlledValue, placeholder, searchable = false, searchPlaceholder = "Search...", onChange }: SkyrimSelectProps) {
  const [open, setOpen] = useState(false);
  const [internalValue, setInternalValue] = useState(initialValue ?? "");
  const [query, setQuery] = useState("");
  const containerRef = useRef<HTMLDivElement>(null);
  const suppressToggleUntilRef = useRef(0);
  const value = controlledValue ?? internalValue;
  const filteredOptions = options.filter((option) => option.toLowerCase().includes(query.trim().toLowerCase()));

  useEffect(() => {
    const closeOnOutsideClick = (event: MouseEvent) => {
      if (!containerRef.current?.contains(event.target as Node)) setOpen(false);
    };
    document.addEventListener("mousedown", closeOnOutsideClick);
    return () => document.removeEventListener("mousedown", closeOnOutsideClick);
  }, []);

  const select = (nextValue: string) => {
    suppressToggleUntilRef.current = Date.now() + 200;
    setInternalValue(nextValue);
    setQuery("");
    setOpen(false);
    onChange?.(nextValue);
  };

  const toggle = () => {
    if (Date.now() < suppressToggleUntilRef.current) return;
    setOpen((current) => !current);
  };

  const onKeyDown = (event: KeyboardEvent) => {
    if (event.key === "Escape") setOpen(false);
    if (event.key === "Enter" || event.key === " ") {
      event.preventDefault();
      setOpen((current) => !current);
      suppressToggleUntilRef.current = Date.now() + 200;
    }
  };

  return (
    <div className="skyrim-dropdown" ref={containerRef}>
      <button className={`skyrim-dropdown-trigger ${open ? "is-open" : ""}`} type="button" aria-haspopup="listbox" aria-expanded={open} onClick={toggle} onKeyDown={onKeyDown}>
        <span className={!value ? "text-parchment/50" : ""}>{value || placeholder || "Select an option"}</span>
        <ChevronDown className={open ? "rotate-180" : ""} size={20} />
      </button>
      {open && (
        <div className="skyrim-dropdown-menu" role="listbox" aria-label="Select option">
          {searchable && (
            <label className="skyrim-dropdown-search">
              <Search size={18} />
              <input autoFocus type="search" value={query} placeholder={searchPlaceholder} onChange={(event) => setQuery(event.target.value)} onKeyDown={(event) => { if (event.key === "Escape") setOpen(false); }} />
            </label>
          )}
          {filteredOptions.map((option) => (
            <button className={`skyrim-dropdown-option ${option === value ? "selected" : ""}`} type="button" role="option" aria-selected={option === value} key={option} onClick={(event) => { event.stopPropagation(); select(option); }}>
              <span>{option}</span>
              {option === value && <Check size={18} />}
            </button>
          ))}
          {!filteredOptions.length && <p className="skyrim-dropdown-empty">No matching options</p>}
        </div>
      )}
    </div>
  );
}
