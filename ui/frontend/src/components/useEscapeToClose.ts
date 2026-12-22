import { useEffect } from "react";
import { useSend } from "@magelight/react";

/** While mounted, Escape closes the modal instead of the whole wardrobe. */
export function useEscapeToClose(onClose: () => void) {
  const send = useSend();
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
}
