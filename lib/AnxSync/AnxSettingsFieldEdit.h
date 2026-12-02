#pragma once

#include <string>

namespace anx {

/**
 * What a settings field does with the text the user typed.
 *
 * Why this is separate from AnxSyncSettingsActivity
 * -------------------------------------------------
 * Each field reacts differently to an empty entry, and each difference is deliberate:
 *
 *   URL       an empty entry clears it, so a user can point the device at a different
 *             server or turn sync off. A bare "https://" counts as empty because the
 *             keyboard is prefilled with the scheme.
 *   username  an empty entry clears it. A username is not a secret and has no
 *             "unchanged" meaning worth preserving.
 *   password  an empty entry KEEPS the stored one. On an e-ink keyboard, opening the
 *             field and confirming without typing is an easy accident, and erasing a
 *             working password would break the sync silently.
 *
 * Getting one of those wrong is invisible until a sync fails, so the rules live here
 * where they can be tested rather than inline in four lambdas.
 */
class SettingsFieldEdit {
 public:
  /** What to do with the stored value, given what the user entered. */
  enum class Action {
    /** Replace the stored value with the entered text. */
    Set,
    /** Clear the stored value. */
    Clear,
    /** Leave the stored value alone. */
    Keep,
  };

  /** The three editable text fields of the Anx Sync settings screen. */
  enum class Field {
    Url,
    Username,
    Password,
  };

  /**
   * Decide what an entry means for `field`.
   *
   * `entered` is exactly what the keyboard returned; no trimming happens here, because
   * the URL field normalises through CredentialUrl and the other two are stored
   * verbatim.
   */
  static Action decide(Field field, const std::string& entered);

  /**
   * The text to prefill the keyboard with for `field`.
   *
   * The URL field is prefilled with a scheme when nothing is stored, so the user does
   * not have to type "https://" on an e-ink keyboard. The password field is never
   * prefilled: it would be rendered into the keyboard buffer, and one accidental
   * toggle of the show-password control on a shared device reveals the secret.
   *
   * @param stored the value currently saved for the field
   */
  static std::string prefill(Field field, const std::string& stored);

  /**
   * True when `entered` is only a scheme and therefore means "no server".
   *
   * The URL keyboard is prefilled with "https://", so confirming without typing
   * produces exactly that. Treating it as a real URL would leave the device
   * "configured" against a server with no host, and the first sync would fail with a
   * network error instead of "set the URL first".
   */
  static bool isBareScheme(const std::string& entered);

  /** The characters a password field replaces its stored value with when displaying. */
  static constexpr const char* kPasswordMask = "******";

 private:
  SettingsFieldEdit() = delete;
};

}  // namespace anx
