// Settings' AI providers page: the services Offcut draws, plans and reviews
// with. One list and one form: selecting an entry fills the form, Add new
// puts a new entry in the list for the form to fill in, Remove removes the
// selected one. Changes take effect at once (keys go to Windows Credential
// Manager, the rest to ai-accounts.txt), so there's nothing for OK to save:
// name and models as they're changed, and provider, URL and key with Add or
// Save changes, once the provider has answered. A key is deleted only when
// no saved entry still uses it, and a new key never goes over an old one.
#pragma once
#include <rapport/rapport.h>
#include <functional>
namespace offcut
{
// `parent` gives the window for its messages.
rap::node ai_providers_page(rap::ui&, std::function<rap::window*()> parent);
}  // namespace offcut
