#include "AnxSettingsFieldEdit.h"

namespace anx {

constexpr const char* SettingsFieldEdit::kPasswordMask;

bool SettingsFieldEdit::isBareScheme(const std::string& entered) {
  // The two schemes the keyboard can be prefilled with. Anything longer is a real
  // attempt at a URL and is left for CredentialUrl to judge.
  return entered == "https://" || entered == "http://";
}

SettingsFieldEdit::Action SettingsFieldEdit::decide(Field field, const std::string& entered) {
  switch (field) {
    case Field::Url:
      // A bare scheme means the user cleared the field: the keyboard prefills one, so
      // confirming without typing produces exactly that.
      if (entered.empty() || isBareScheme(entered)) return Action::Clear;
      return Action::Set;
    case Field::Username:
      // Not a secret, and has no "unchanged" meaning worth preserving, so an empty
      // entry is a deliberate clear.
      if (entered.empty()) return Action::Clear;
      return Action::Set;
    case Field::Password:
      // An empty entry keeps what is stored. Opening the field and confirming without
      // typing is an easy accident on an e-ink keyboard, and erasing a working
      // password breaks the sync silently - the user would only find out when the
      // next sync fails to authenticate.
      if (entered.empty()) return Action::Keep;
      return Action::Set;
  }
  return Action::Keep;
}

std::string SettingsFieldEdit::prefill(Field field, const std::string& stored) {
  switch (field) {
    case Field::Url:
      // Prefill the stored URL, or a scheme if there is none, so the user does not
      // have to type "https://" on an e-ink keyboard.
      return stored.empty() ? std::string("https://") : stored;
    case Field::Username:
      // A username is not secret; showing it saves retyping.
      return stored;
    case Field::Password:
      // Never prefill: the value would be rendered into the keyboard buffer, and one
      // accidental toggle of the show-password control on a shared device reveals it.
      return std::string();
  }
  return std::string();
}

}  // namespace anx
