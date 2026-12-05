#include "ai_providers_page.h"
#include <rapport/sys.h>
#include <algorithm>
#include <atomic>
#include <memory>
#include <thread>
#include "ai_provider.h"
#include "chatgpt_auth.h"
#include "settings.h"
namespace offcut
{
namespace
{
// Sign in with ChatGPT (docs/ux-design.md section 8): an OAuth session in
// place of a key, which plans and reviews but can't draw. Looked up by id at
// run time, so the page works whatever the registry holds.
constexpr const char* chatgpt_id = "chatgpt";

const ai_provider* lookup_provider(const std::string& id)
{
    for (const auto& p : ai_providers())
        if (p.id == id)
            return &p;
    return nullptr;
}
// A browser sign-in in place of a key.
bool signs_in(const std::string& provider)
{
    const auto* p = lookup_provider(provider);
    return p && p->auth == ai_auth::oauth_session;
}
// Providers that plan and review only: no image model.
bool plan_only(const std::string& provider)
{
    const auto* p = lookup_provider(provider);
    return p && !p->can_draw;
}
bool draws(const ai_account& a) { return !plan_only(a.provider); }
bool plans(const ai_account& a) { return !a.reasoning_model.empty(); }
std::string can_text(const ai_account& a)
{
    if (!draws(a))
        return "Plan · review";
    return plans(a) ? "Draw · plan · review" : "Draw";
}

// Whether an entry's key (or sign-in) works, as asked when the page opens.
struct entry_status
{
    enum class check
    {
        checking,
        connected,
        failed
    } state = check::checking;
    std::string why, detail;
};

rap::icon status_icon(entry_status::check s)
{
    return rap::icon::drawn(
        [s](rap::painter& p, rap::size_f size)
        {
            const float d = std::min(size.w, size.h) - 4, x = (size.w - d) / 2, y = (size.h - d) / 2;
            if (s == entry_status::check::connected)
            {
                const rap::color green{46, 160, 67};
                p.line({x, y + d * .55f}, {x + d * .38f, y + d * .9f}, green, 2);
                p.line({x + d * .38f, y + d * .9f}, {x + d, y + d * .12f}, green, 2);
            }
            else if (s == entry_status::check::failed)
            {
                const rap::color red{207, 34, 46};
                p.line({x + d * .1f, y + d * .1f}, {x + d * .9f, y + d * .9f}, red, 2);
                p.line({x + d * .9f, y + d * .1f}, {x + d * .1f, y + d * .9f}, red, 2);
            }
            else
                p.circle({size.w / 2, size.h / 2}, d / 4, rap::paint{rap::theme_color::mid}, std::nullopt);
        });
}

// Columns: Name, Provider, Can, Model, Status.
constexpr size_t status_column = 4;

// A row of the list as the form below it has it: the connection fields as
// typed (provider, URL, key: Add or Save changes checks them with the
// provider before they're kept), and whether it's a new entry not added yet.
struct row_state
{
    entry_status status;
    bool draft = false;
    std::string provider, url, key;
};

class provider_rows : public rap::list_model
{
public:
    using rap::list_model::notify_changed;
    using rap::list_model::notify_reset;
    ai_accounts accounts;          // the saved entries, and drafts (state[i].draft) where Add new put them
    std::vector<row_state> state;  // alongside accounts.entries

    // Provider, URL or key typed and not saved yet.
    bool edited(size_t row) const
    {
        if (row >= state.size() || state[row].draft)
            return false;
        const auto& a = accounts.entries[row];
        const auto& r = state[row];
        return r.provider != a.provider || (find_ai_provider(r.provider).typed_url && trim_ai_key(r.url) != a.base_url) || !trim_ai_key(r.key).empty();
    }
    bool draft(size_t row) const { return row < state.size() && state[row].draft; }

    size_t row_count() const override { return accounts.entries.size(); }
    rap::icon icon(size_t row, size_t column) const override
    {
        if (column != status_column || row >= state.size() || draft(row) || edited(row))
            return {};
        return status_icon(state[row].status.state);
    }
    std::string text(size_t row, size_t column) const override
    {
        if (row >= accounts.entries.size())
            return "";
        const ai_account& a = accounts.entries[row];
        if (draft(row))
            switch (column)
            {
                case 0:
                    return a.name.empty() ? "New " + find_ai_provider(a.provider).name : a.name;
                case 1:
                    return find_ai_provider(a.provider).name;
                case status_column:
                    return "Not added yet";
                default:
                    return "";
            }
        switch (column)
        {
            case 0:
                return a.name;
            case 1:
                return find_ai_provider(a.provider).name;
            case 2:
                return can_text(a);
            case 3:
                // The drawing model; an entry that can't draw shows what it plans with.
                if (!draws(a))
                    return a.reasoning_model.empty() ? "Choose a reasoning model" : a.reasoning_model;
                return a.model.empty() ? "Type a model name" : a.model;
            default:
                if (edited(row))
                    return "Changes not saved";
                if (row >= state.size())
                    return "";
                switch (state[row].status.state)
                {
                    case entry_status::check::connected:
                        return signs_in(a.provider) ? "Signed in" : "Connected";
                    case entry_status::check::failed:
                        return state[row].status.why;
                    default:
                        return "Checking…";
                }
        }
    }
    std::string tooltip(size_t row, size_t column, rap::point_f) const override
    {
        if (row >= accounts.entries.size())
            return {};
        const ai_account& a = accounts.entries[row];
        if (draft(row))
            return "Not added yet: fill in the form below, then Add.";
        if (column == status_column)
            return edited(row) ? "The provider, URL or key typed below isn't saved yet: Save changes checks and keeps it, Revert drops it."
                               : row < state.size() ? state[row].status.detail : std::string();
        if (column == 1)
            return a.base_url;
        if (column == 2 || column == 3)
        {
            std::string t = draws(a) ? "Draws with " + (a.model.empty() ? std::string("no model yet") : a.model) : std::string("Can't draw");
            t += plans(a) ? "; plans and reviews with " + a.reasoning_model : draws(a) ? "; no reasoning model, so it doesn't plan" : "";
            return t + ".";
        }
        return {};
    }
};

// The two defaults kept pointing at entries that can do the job: "Draws
// with" at one that draws, "Plans and reviews with" at one with a reasoning
// model (or none).
void fix_defaults(ai_accounts& c)
{
    if (const auto* d = c.find(c.default_id); !d || !draws(*d))
    {
        const auto it = std::ranges::find_if(c.entries, draws);
        c.default_id = it == c.entries.end() ? std::string() : it->id;
    }
    if (!c.plans_id.empty() && !c.find(c.plans_id))
        c.plans_id.clear();
    if (c.plans_id.empty())
        if (const auto it = std::ranges::find_if(c.entries, plans); it != c.entries.end())
            c.plans_id = it->id;
}

void sign_out_quietly(const std::string& target)
{
    std::thread(
        [target]
        {
            try
            {
                chatgpt_sign_out(target);
            }
            catch (const std::exception&)
            {
            }
        })
        .detach();
}

struct providers_state : std::enable_shared_from_this<providers_state>
{
    rap::ui& ui;
    std::function<rap::window*()> parent;
    provider_rows rows;
    // The Provider drop-down's providers, in its order: the registry's, with
    // Sign in with ChatGPT straight after OpenAI.
    std::vector<const ai_provider*> kinds;
    rap::list* list = nullptr;
    rap::button *add_new = nullptr, *duplicate = nullptr, *remove = nullptr;
    rap::drop_down* kind = nullptr;
    rap::entry *entry_name = nullptr, *url = nullptr, *key = nullptr;
    rap::stack* credential = nullptr;  // "key" or "chatgpt"
    rap::label *key_hint = nullptr, *key_link = nullptr, *status = nullptr, *verify_link = nullptr;
    rap::button *save_button = nullptr, *stop = nullptr, *revert = nullptr, *sign_in = nullptr, *sign_in_stop = nullptr;
    rap::drop_down* model = nullptr;
    rap::combo *typed_model = nullptr, *reasoning = nullptr;
    rap::drop_down *draws_with = nullptr, *plans_with = nullptr;
    std::vector<std::string> draw_ids, plan_ids;  // the two defaults' items; plan_ids[0] is "none"
    rap::label* roles_note = nullptr;
    // The check or sign-in under way (told to stop when the page goes), and
    // the row it's for; and the Status column's checks.
    std::shared_ptr<std::atomic_bool> adding;
    std::string adding_row;
    std::shared_ptr<std::atomic_bool> checks = std::make_shared<std::atomic_bool>(false);
    int drafts_made = 0;
    rap::subscription first_show;
    bool shown = false;
    // Entries this page removed, so a merge doesn't bring them back.
    std::vector<std::string> removed_ids;

    providers_state(rap::ui& u, std::function<rap::window*()> p) : ui(u), parent(std::move(p))
    {
        for (const auto& k : ai_providers())
            if (k.id != chatgpt_id)
            {
                kinds.push_back(&k);
                if (k.id == "openai")
                    if (const auto* c = lookup_provider(chatgpt_id))
                        kinds.push_back(c);
            }
        if (const auto* c = lookup_provider(chatgpt_id); c && std::ranges::find(kinds, c) == kinds.end())
            kinds.push_back(c);
    }
    ~providers_state()
    {
        checks->store(true);
        if (adding)
            adding->store(true);
    }

    int kind_index(const std::string& provider) const
    {
        const auto it = std::ranges::find(kinds, provider, &ai_provider::id);
        return it == kinds.end() ? 0 : int(it - kinds.begin());
    }
    const ai_provider& chosen() const { return *kinds[size_t(std::clamp(kind->current(), 0, int(kinds.size()) - 1))]; }
    std::optional<size_t> selected() const
    {
        const auto sel = list->selection();
        if (sel.empty() || sel.front() >= rows.accounts.entries.size())
            return std::nullopt;
        return sel.front();
    }
    std::optional<size_t> row_of(const std::string& id) const
    {
        for (size_t i = 0; i < rows.accounts.entries.size(); ++i)
            if (rows.accounts.entries[i].id == id)
                return i;
        return std::nullopt;
    }
    // The list as saved: without entries not added yet.
    ai_accounts saved_list() const
    {
        ai_accounts c = rows.accounts;
        c.entries.clear();
        for (size_t i = 0; i < rows.accounts.entries.size(); ++i)
            if (!rows.draft(i))
                c.entries.push_back(rows.accounts.entries[i]);
        return c;
    }

    // One line, cut with "…" if long (the whole text is its tooltip), so a
    // message never changes the group's height.
    void set_status(const std::string& text)
    {
        status->set_text(text.empty() ? std::string(" ") : text);
        status->set_tooltip(text);
    }
    void show_verify(bool on) { verify_link->set_visible(on); }

    void complain(const std::string& text, const std::string& detail = {})
    {
        ui.message(parent(), {.icon = rap::message_spec::icon::error, .title = "AI providers", .text = text, .detail = detail}, [](rap::dialog_role) {});
    }

    // Another Offcut window or instance may have saved since this page
    // loaded: entries it added are kept, not overwritten by this page's list.
    void merge(const ai_accounts& disk)
    {
        std::vector<ai_account> added;
        for (const auto& a : disk.entries)
            if (!rows.accounts.find(a.id) && std::ranges::find(removed_ids, a.id) == removed_ids.end())
                added.push_back(a);
        if (added.empty())
            return;
        for (auto& a : added)
        {
            rows.accounts.entries.push_back(a);
            rows.state.push_back({.provider = a.provider, .url = a.base_url});
        }
        rows.notify_reset();
        check(added);
    }

    // Writes the list (without drafts). If the saved list can't be read it
    // isn't overwritten: what's in it would be lost.
    bool save(bool fix = true)
    {
        ai_accounts disk;
        try
        {
            disk = saved_ai_accounts();
        }
        catch (const std::exception& e)
        {
            complain("Offcut couldn't read its saved AI provider list, so it won't write over it.",
                     std::string(e.what()) + "\n\nThe list is " + (settings_directory() / "ai-accounts.txt").string() + ".");
            return false;
        }
        merge(disk);
        ai_accounts out = saved_list();
        if (fix)
            fix_defaults(out);
        rows.accounts.default_id = out.default_id;
        rows.accounts.plans_id = out.plans_id;
        try
        {
            save_ai_accounts(out);
            return true;
        }
        catch (const std::exception& e)
        {
            complain("Offcut couldn't save the AI provider list.", e.what());
            return false;
        }
    }

    // Whether an entry other than `except`, on this page or in the saved
    // list, uses a key or sign-in. If the saved list can't be read, it
    // might: so it counts as used.
    bool in_use(const std::string& target, const std::string& except) const
    {
        if (target.empty())
            return false;
        const auto uses = [&](const ai_account& b) { return b.id != except && b.credential_target == target; };
        if (std::ranges::any_of(rows.accounts.entries, uses))
            return true;
        try
        {
            return std::ranges::any_of(saved_ai_accounts().entries, uses);
        }
        catch (const std::exception&)
        {
            return true;
        }
    }
    // An id no entry here or in the saved list has, whose credential name
    // holds nothing already.
    std::string fresh_id(const std::string& provider) const
    {
        ai_accounts taken = rows.accounts;
        try
        {
            for (auto& b : saved_ai_accounts().entries)
                taken.entries.push_back(b);
        }
        catch (const std::exception&)
        {
        }
        for (;;)
        {
            auto id = new_ai_account_id(taken, provider);
            const auto t = ai_credential_target(id);
            if (!ai_key_saved(t) && !chatgpt_signed_in(t) && !in_use(t, {}))
                return id;
            taken.entries.push_back({.id = id});
        }
    }
    // Where a new key or sign-in for entry `id` goes: never over one that's
    // there already, so a key is only replaced once the new one is saved.
    std::string fresh_target(const std::string& id) const
    {
        const auto used = [&](const std::string& t) { return ai_key_saved(t) || chatgpt_signed_in(t) || in_use(t, {}); };
        auto t = ai_credential_target(id);
        for (int n = 2; used(t); ++n)
            t = ai_credential_target(id + "-" + std::to_string(n));
        return t;
    }
    // A removed or replaced key or sign-in, deleted only if nothing here or
    // in the saved list still uses it.
    void release(const ai_account& gone)
    {
        if (gone.credential_target.empty() || in_use(gone.credential_target, gone.id))
            return;
        if (signs_in(gone.provider))
        {
            // Revoking talks to OpenAI: on a worker.
            std::thread(
                [weak = weak_from_this(), target = gone.credential_target, &ui = ui]
                {
                    std::string error;
                    try
                    {
                        chatgpt_sign_out(target);
                    }
                    catch (const std::exception& e)
                    {
                        error = e.what();
                    }
                    if (!error.empty())
                        ui.post(
                            [weak, error]
                            {
                                if (auto s = weak.lock())
                                    s->complain("Offcut couldn't sign out of ChatGPT.", error);
                            });
                })
                .detach();
            return;
        }
        try
        {
            clear_ai_key(gone.credential_target);
        }
        catch (const std::exception& e)
        {
            complain("Windows Credential Manager couldn't remove the old key.", e.what());
        }
    }

    // The buttons and fields as the selected row and what's under way allow.
    void update()
    {
        const bool busy = adding != nullptr;
        const auto row = selected();
        const bool has = row.has_value(), draft = has && rows.draft(*row), edited = has && rows.edited(*row);
        const ai_account* a = has ? &rows.accounts.entries[*row] : nullptr;
        add_new->set_enabled(!busy);
        remove->set_enabled(has && !(busy && a->id == adding_row));
        duplicate->set_enabled(has && !draft && !busy);
        const auto& p = chosen();
        const bool session = signs_in(p.id);
        // Every row of the form stays, whatever the provider, so it keeps its
        // height: rows that don't apply are read-only, disabled or blank
        // instead of hidden, and the key and sign-in rows are pages of one
        // stack, sized to the larger.
        credential->show(session ? "chatgpt" : "key");
        kind->set_enabled(has && !busy);
        entry_name->set_enabled(has);
        url->set_enabled(has && !busy);
        url->set_read_only(!p.typed_url);
        // The saved key is used unless another is typed.
        const bool saved_key = a && !draft && a->provider == p.id && !a->credential_target.empty() && !session;
        key->set_placeholder(p.auth == ai_auth::none ? "Not needed" : saved_key ? "Saved: type a new key to replace it" : "");
        key->set_enabled(has && !busy && p.auth != ai_auth::none);
        key_hint->set_text(p.key_hint);
        key_link->set_text("Make a key on " + p.name + "…");
        key_link->set_visible(!p.key_page.empty());
        sign_in->set_enabled(has && !busy);
        sign_in->set_text(a && !draft && signs_in(a->provider) ? "_Sign in again…" : "_Sign in with ChatGPT…");
        sign_in_stop->set_visible(busy && session);
        const bool key_ok = p.auth != ai_auth::api_key || saved_key || !trim_ai_key(key->text()).empty();
        const bool url_ok = !p.typed_url || !trim_ai_key(url->text()).empty();
        save_button->set_text(draft ? "_Add" : "_Save changes");
        save_button->set_enabled(!busy && !session && (draft || edited) && key_ok && url_ok);
        save_button->set_tooltip(session ? "Signing in with ChatGPT adds it"
                                         : "Checks with the provider (it reads the model list; no images are uploaded), then saves");
        stop->set_visible(busy && !session);
        revert->set_enabled(!busy && edited);
    }

    // The two defaults' choices, and what Auto will do with them.
    void show_roles()
    {
        const auto c = saved_list();
        std::vector<std::string> items;
        draw_ids.clear();
        int current = -1;
        for (const auto& a : c.entries)
            if (draws(a))
            {
                if (a.id == c.default_id)
                    current = int(draw_ids.size());
                draw_ids.push_back(a.id);
                items.push_back(a.name);
            }
        if (draw_ids.empty())
            items = {"Nothing: add a provider that draws"};
        draws_with->set_items(items);
        draws_with->set_current(draw_ids.empty() ? 0 : std::max(current, 0));
        draws_with->set_enabled(draw_ids.size() > 1 || (draw_ids.size() == 1 && current < 0));

        items = {"Nothing: Auto uses template prompts"};
        plan_ids = {""};
        current = 0;
        for (const auto& a : c.entries)
            if (plans(a))
            {
                if (a.id == c.plans_id)
                    current = int(plan_ids.size());
                plan_ids.push_back(a.id);
                items.push_back(a.name + " · " + a.reasoning_model);
            }
        plans_with->set_items(items);
        plans_with->set_current(current);
        plans_with->set_enabled(plan_ids.size() > 1);

        const ai_account* drawer = draw_ids.empty() ? nullptr : c.find(draw_ids[size_t(std::max(0, draws_with->current()))]);
        const ai_account* planner = c.plans_account();
        std::string note;
        if (!drawer && !planner)
            note = c.entries.empty() ? "With no provider, Auto arranges the picture locally." : "Choose a model for an entry to draw or plan with.";
        else if (!planner)
            note = "Auto will draw once from a template, without planning: give an entry a reasoning model to plan and review.";
        else if (!drawer)
            note = "Auto can plan and arrange, but not draw: add a provider that draws.";
        else
            note = "Auto plans and reviews with " + planner->name + ", and draws with " + drawer->name + ".";
        roles_note->set_text(note);
        roles_note->set_tooltip(note);
    }

    // The model choices for the selected entry: the drawing model from its
    // listed models (typed for a compatible server; none for an entry that
    // can't draw), and the reasoning model, typed or chosen from the list.
    // An entry not added yet has none: they come from Add.
    void show_model()
    {
        const auto row = selected();
        const ai_account* a = row && !rows.draft(*row) ? &rows.accounts.entries[*row] : nullptr;
        const bool typed = a && draws(*a) && find_ai_provider(a->provider).model_list == ai_model_list::compatible;
        model->set_visible(!typed);
        typed_model->set_visible(typed);
        model->set_enabled(a && draws(*a));
        reasoning->set_enabled(a != nullptr);
        if (!a)
        {
            model->set_items(row ? std::vector<std::string>{"Chosen once it's added"} : std::vector<std::string>{});
            model->set_current(row ? 0 : -1);
            reasoning->set_items({});
            reasoning->set_text("");
            return;
        }
        // An entry that signs in lists its reasoning models; others are typed.
        reasoning->set_items(draws(*a) ? a->reasoning_models : a->models);
        reasoning->set_text(a->reasoning_model);
        reasoning->set_tooltip(draws(*a) ? "The vision chat model this entry plans and reviews with: choose one, or type it as the provider names it. Empty: it only draws."
                                         : "The model this entry plans and reviews with.");
        if (!draws(*a))
        {
            model->set_items({"Can't draw: choose another entry to draw with"});
            model->set_current(0);
            return;
        }
        if (typed)
        {
            typed_model->set_items(a->models);
            typed_model->set_text(a->model);
            return;
        }
        auto items = a->models;
        if (!a->model.empty() && std::ranges::find(items, a->model) == items.end())
            items.insert(items.begin(), a->model);
        const int current = int(std::ranges::find(items, a->model) - items.begin());
        // Models that need a paid balance say so; the choice is by position.
        for (auto& item : items)
            item = ai_model_label(*a, item);
        model->set_items(items);
        model->set_current(current);
    }

    // The form filled from the selected row: its name, and its connection
    // fields as last typed (saved, or edited and not saved yet).
    void show_form()
    {
        const auto row = selected();
        if (row)
        {
            const auto& r = rows.state[*row];
            kind->set_current(kind_index(r.provider));
            entry_name->set_text(rows.accounts.entries[*row].name);
            url->set_text(r.url);
            key->set_text(r.key);
        }
        else
        {
            entry_name->set_text("");
            url->set_text("");
            key->set_text("");
        }
        show_verify(false);
        show_model();
        update();
    }

    void reload(const std::string& select = {})
    {
        rows.notify_reset();
        list->select({});
        for (size_t i = 0; i < rows.accounts.entries.size(); ++i)
            if (rows.accounts.entries[i].id == select)
            {
                list->select({i});
                list->set_current(i);
            }
        if (!rows.accounts.entries.empty() && !selected())
        {
            list->select({0});
            list->set_current(0);
        }
        show_form();
        show_roles();
    }

    // Each entry tried on its provider (GET models; a ChatGPT entry first
    // refreshes its sign-in), on a worker: the Status column says whether it
    // works, and why not. Never uploads images.
    void check(std::vector<ai_account> entries)
    {
        std::thread(
            [weak = weak_from_this(), entries = std::move(entries), flag = checks, &ui = ui]
            {
                for (const ai_account& a : entries)
                {
                    if (flag->load())
                        return;
                    entry_status st{.state = entry_status::check::connected};
                    std::vector<std::string> models, paid, reasoning;
                    std::string key;
                    // A sign-in that's gone needs no request to say so.
                    const bool signed_out = signs_in(a.provider) && !chatgpt_signed_in(a.credential_target);
                    if (signed_out)
                        st = {entry_status::check::failed, "Not signed in", "The ChatGPT sign-in is no longer in Windows Credential Manager: Sign in again below."};
                    else
                        try
                        {
                            const auto& p = find_ai_provider(a.provider);
                            if (signs_in(a.provider))
                                key = chatgpt_access_token(a.credential_target, flag.get());
                            else
                                key = load_account_key(a);
                            models = list_ai_models(p, a.base_url, key, flag.get(), &paid, &reasoning);
                        }
                        catch (const ai_cancelled&)
                        {
                            return;
                        }
                        catch (const std::exception& e)
                        {
                            st = {entry_status::check::failed, redact_ai_secret(ai_failure_summary(e), key), redact_ai_secret(ai_failure_detail(e), key)};
                        }
                    ui.post(
                        [weak, a, st, models = std::move(models), paid = std::move(paid), reasoning = std::move(reasoning)]
                        {
                            auto s = weak.lock();
                            if (!s || !s->list)
                                return;
                            const auto i = s->row_of(a.id);
                            // Gone, or since changed: what was checked isn't what's saved.
                            if (!i || s->rows.draft(*i) || s->rows.accounts.entries[*i].credential_target != a.credential_target ||
                                s->rows.accounts.entries[*i].base_url != a.base_url)
                                return;
                            auto& b = s->rows.accounts.entries[*i];
                            s->rows.state[*i].status = st;
                            if (st.state == entry_status::check::connected && (paid != b.paid_models || reasoning != b.reasoning_models))
                            {
                                b.paid_models = paid;  // these two only for this session's list: not saved
                                b.reasoning_models = reasoning;
                                if (s->selected() == i)
                                    s->show_model();
                            }
                            // Keep the cached list current; the chosen models stay.
                            const bool empty_choice = draws(b) ? b.model.empty() : b.reasoning_model.empty();
                            if (st.state == entry_status::check::connected && !models.empty() && (models != b.models || empty_choice))
                            {
                                b.models = models;
                                // A recovered entry: choose as Add would.
                                if (draws(b) && b.model.empty())
                                    b.model = default_ai_model(find_ai_provider(b.provider), models, {}, paid);
                                else if (!draws(b) && b.reasoning_model.empty())
                                    b.reasoning_model = default_ai_model(find_ai_provider(b.provider), models);
                                s->save();
                                if (s->selected() == i)
                                    s->show_model();
                                s->show_roles();
                            }
                            s->rows.notify_changed(*i, 1);
                        });
                }
            })
            .detach();
    }

    // Add new: a row for the form to fill in, kept only once Add works.
    void add_draft()
    {
        if (adding)
            return;
        const ai_provider& p = *kinds.front();
        ai_account a;
        a.id = "~new-" + std::to_string(++drafts_made);  // never saved: Add gives it a real one
        a.provider = p.id;
        a.base_url = p.base_url;
        rows.accounts.entries.push_back(a);
        rows.state.push_back({.draft = true, .provider = a.provider, .url = a.base_url});
        set_status("Choose the provider and paste its key, then Add.");
        reload(a.id);
        kind->focus();
    }

    // Add (a new entry) or Save changes (its provider, URL or key): checked
    // with the provider on a worker first.
    void save_connection()
    {
        const auto row = selected();
        if (adding || !row || signs_in(chosen().id))
            return;
        const ai_provider p = chosen();
        const ai_account a = rows.accounts.entries[*row];
        const bool draft = rows.draft(*row);
        const std::string typed = trim_ai_key(key->text());
        std::string base_url = p.typed_url ? trim_ai_key(url->text()) : p.base_url, typed_key, use_key;
        show_verify(false);
        try
        {
            split_ai_url(base_url);
            if (typed.empty() && !draft && a.provider == p.id && !a.credential_target.empty() && p.auth != ai_auth::none)
            {
                // The saved key, for a new URL.
                use_key = load_account_key(a);
                if (use_key.empty() && p.auth == ai_auth::api_key)
                    throw std::runtime_error("Its saved key is gone from Windows Credential Manager: paste the key.");
            }
            else
                use_key = typed_key = validate_provider_key(p, key->text());
        }
        catch (const std::exception& e)
        {
            set_status(e.what());
            return;
        }
        const auto host = split_ai_url(base_url).host;
        set_status("Checking with " + host + "… This reads the model list; no images are uploaded.");
        adding = std::make_shared<std::atomic_bool>(false);
        adding_row = a.id;
        update();
        struct result
        {
            std::vector<std::string> models, paid, reasoning;
            std::string error;
            bool verification = false;  // the note looks like OpenAI's organization verification
        };
        std::thread(
            [weak = weak_from_this(), flag = adding, id = a.id, p, base_url, typed_key, use_key, &ui = ui]
            {
                result r;
                try
                {
                    r.models = list_ai_models(p, base_url, use_key, flag.get(), &r.paid, &r.reasoning);
                }
                catch (const ai_cancelled&)
                {
                    return;
                }
                catch (const std::exception& e)
                {
                    r.error = redact_ai_secret(ai_failure_detail(e), use_key);
                    const auto* h = dynamic_cast<const ai_http_error*>(&e);
                    r.verification = p.id == "openai" && ((h && h->status == 403) || std::string_view(e.what()).find("verif") != std::string_view::npos);
                }
                ui.post(
                    [weak, flag, id, p, base_url, typed_key, r = std::move(r)]
                    {
                        auto s = weak.lock();
                        if (!s || s->adding != flag)
                            return;  // gone, or stopped
                        s->adding.reset();
                        s->connected(id, p, base_url, typed_key, r.models, r.paid, r.reasoning, r.error, r.verification);
                        s->update();
                    });
            })
            .detach();
    }

    void connected(const std::string& id, const ai_provider& p, const std::string& base_url, const std::string& typed_key,
                   const std::vector<std::string>& models, const std::vector<std::string>& paid, const std::vector<std::string>& reasoning,
                   const std::string& error, bool verification)
    {
        const auto i = row_of(id);
        if (!i)
            return;  // removed meanwhile
        if (!error.empty())
        {
            set_status(error);
            show_verify(verification);
            return;
        }
        const ai_account before = rows.accounts.entries[*i];
        const row_state before_state = rows.state[*i];
        const bool same = !before_state.draft && before.provider == p.id;
        ai_account a = before;
        if (before_state.draft)
            a.id = fresh_id(p.id);
        a.provider = p.id;
        a.base_url = base_url;
        a.models = models;
        a.paid_models = paid;
        a.reasoning_models = reasoning;
        if (plan_only(p.id))
        {
            a.model.clear();
            a.reasoning_model = models.empty() && same ? before.reasoning_model : default_ai_model(p, models, same ? before.reasoning_model : "", paid);
        }
        else
        {
            a.model = models.empty() && same ? before.model : default_ai_model(p, models, same ? before.model : "", paid);  // a free model first
            if (!same)
                a.reasoning_model.clear();
        }
        if (a.name.empty())
            a.name = new_ai_account_name(saved_list(), p, "");
        // A new key goes under a name of its own; the old one is deleted
        // only once the list using the new one is saved.
        std::string stored;
        if (!typed_key.empty())
        {
            stored = fresh_target(a.id);
            try
            {
                store_ai_key(typed_key, stored);
            }
            catch (const std::exception& e)
            {
                set_status(std::string("Windows Credential Manager couldn't keep the key: ") + e.what());
                return;
            }
            a.credential_target = stored;
        }
        else if (p.auth == ai_auth::none || before.provider != p.id)
            a.credential_target.clear();
        rows.accounts.entries[*i] = a;
        rows.state[*i] = {.status = {.state = entry_status::check::connected}, .provider = a.provider, .url = a.base_url};
        if (!save())
        {
            if (!stored.empty())
                try
                {
                    clear_ai_key(stored);
                }
                catch (const std::exception&)
                {
                }
            if (const auto j = row_of(a.id))
            {
                rows.accounts.entries[*j] = before;
                rows.state[*j] = before_state;
            }
            reload(before.id);
            return;
        }
        if (before.credential_target != a.credential_target)
            release(before);
        const auto& m = plan_only(p.id) ? a.reasoning_model : a.model;
        const std::string done = (before_state.draft ? "Added " : "Saved ") + a.name;
        set_status(m.empty() ? done + ". The server lists no models: type the model name below." : done + ", using " + m + ".");
        reload(a.id);
    }

    // Sign in with ChatGPT for the selected row: the browser sign-in on a
    // worker, as Tortilla's "Sign in with the browser" does; Stop cancels
    // it. Success makes the row a ChatGPT entry with its listed models for
    // the reasoning model.
    void sign_in_selected()
    {
        const auto row = selected();
        if (adding || !row || !signs_in(chosen().id))
            return;
        const ai_provider p = chosen();
        const ai_account a = rows.accounts.entries[*row];
        const std::string id = rows.draft(*row) ? fresh_id(p.id) : a.id, target = fresh_target(id);
        show_verify(false);
        set_status("Waiting for the browser… approve Offcut there.");
        adding = std::make_shared<std::atomic_bool>(false);
        adding_row = a.id;
        update();
        struct result
        {
            bool signed_in = false;
            std::string label, error, list_error;
            std::vector<std::string> models;
        };
        std::thread(
            [weak = weak_from_this(), flag = adding, row_id = a.id, p, id, target, &ui = ui]
            {
                result r;
                try
                {
                    r.label = chatgpt_sign_in(target, flag.get()).label;
                    r.signed_in = true;
                }
                catch (const ai_cancelled&)
                {
                    return;
                }
                catch (const std::exception& e)
                {
                    r.error = e.what();
                }
                if (r.signed_in)
                {
                    std::string token;
                    try
                    {
                        token = chatgpt_access_token(target, flag.get());
                        r.models = list_ai_models(p, p.base_url, token, flag.get());
                    }
                    catch (const ai_cancelled&)
                    {
                    }
                    catch (const std::exception& e)
                    {
                        r.list_error = redact_ai_secret(ai_failure_summary(e), token);
                    }
                    if (flag->load())
                    {
                        // Stopped after the browser approved: nothing is kept.
                        sign_out_quietly(target);
                        return;
                    }
                }
                ui.post(
                    [weak, flag, row_id, p, id, target, r = std::move(r)]
                    {
                        auto s = weak.lock();
                        if (!s || s->adding != flag)
                        {
                            if (r.signed_in)
                                sign_out_quietly(target);
                            return;  // gone, or stopped
                        }
                        s->adding.reset();
                        s->signed_in(row_id, p, id, target, r.signed_in, r.label, r.error, r.list_error, r.models);
                        s->update();
                    });
            })
            .detach();
    }

    void signed_in(const std::string& row_id, const ai_provider& p, const std::string& id, const std::string& target, bool ok, const std::string& label,
                   const std::string& error, const std::string& list_error, const std::vector<std::string>& models)
    {
        const auto i = row_of(row_id);
        if (!i)
        {
            if (ok)
                sign_out_quietly(target);
            return;  // removed meanwhile
        }
        if (!ok)
        {
            set_status(error.empty() ? std::string("The sign-in didn't finish.") : error);
            return;
        }
        const ai_account before = rows.accounts.entries[*i];
        const row_state before_state = rows.state[*i];
        ai_account a = before;
        a.id = id;
        a.provider = p.id;
        if (a.name.empty())
            a.name = label.empty() ? std::string("ChatGPT") : "ChatGPT (" + label + ")";
        a.base_url = p.base_url;
        a.models = models;
        a.paid_models.clear();
        a.model.clear();
        a.reasoning_model = models.empty() ? p.preferred_model : default_ai_model(p, models, before.provider == p.id ? before.reasoning_model : "");
        a.credential_target = target;
        rows.accounts.entries[*i] = a;
        rows.state[*i] = {.status = list_error.empty() ? entry_status{.state = entry_status::check::connected}
                                                       : entry_status{entry_status::check::failed, list_error, list_error + "."},
                          .provider = a.provider,
                          .url = a.base_url};
        if (!save())
        {
            sign_out_quietly(target);
            if (const auto j = row_of(a.id))
            {
                rows.accounts.entries[*j] = before;
                rows.state[*j] = before_state;
            }
            reload(before.id);
            return;
        }
        if (before.credential_target != a.credential_target)
            release(before);
        std::string text = "Signed in as " + (label.empty() ? a.name : label) + ".";
        if (!list_error.empty())
            text += " Offcut couldn't list its models (" + list_error + "): type the reasoning model below.";
        else if (!a.reasoning_model.empty())
            text += " It plans and reviews with " + a.reasoning_model + ".";
        if (std::ranges::none_of(saved_list().entries, draws))
            text += " Add another provider to draw with.";
        set_status(text);
        reload(a.id);
    }

    void stop_adding(const std::string& text)
    {
        if (adding)
            adding->store(true);
        adding.reset();
        set_status(text);
        update();
    }

    // The connection fields back as saved.
    void revert_selected()
    {
        const auto row = selected();
        if (!row || rows.draft(*row) || adding)
            return;
        const auto& a = rows.accounts.entries[*row];
        auto& r = rows.state[*row];
        r.provider = a.provider;
        r.url = a.base_url;
        r.key.clear();
        rows.notify_changed(*row, 1);
        set_status("");
        show_form();
    }

    void remove_selected()
    {
        const auto row = selected();
        if (!row)
            return;
        const ai_account a = rows.accounts.entries[*row];
        if (rows.draft(*row))
        {
            // Never saved: nothing to ask about.
            if (adding && adding_row == a.id)
                stop_adding("");
            rows.accounts.entries.erase(rows.accounts.entries.begin() + std::ptrdiff_t(*row));
            rows.state.erase(rows.state.begin() + std::ptrdiff_t(*row));
            set_status("");
            reload();
            return;
        }
        const auto& p = find_ai_provider(a.provider);
        const bool shared = in_use(a.credential_target, a.id);
        std::string detail;
        if (a.credential_target.empty())
            detail = "It uses no key, so nothing else is stored for it.";
        else if (signs_in(a.provider))
            detail = shared ? "Offcut stays signed in to ChatGPT: other entries use the same sign-in."
                            : "Offcut signs out: it ends this sign-in at OpenAI and deletes it from Windows Credential Manager. Your ChatGPT account and "
                              "plan aren't affected.";
        else
            detail = shared ? "Its key stays in Windows Credential Manager: other entries use it too."
                            : "Offcut deletes its key from Windows Credential Manager. The key itself stays valid until you revoke it " +
                                  (p.key_page.empty() ? std::string("on the server.") : "on " + p.name + "'s site.");
        ui.message(parent(),
                   {.icon = rap::message_spec::icon::question,
                    .title = "AI providers",
                    .text = "Remove “" + a.name + "”?",
                    .detail = detail,
                    .buttons = {rap::dialog_role::yes, rap::dialog_role::no}},
                   [weak = weak_from_this(), a](rap::dialog_role role)
                   {
                       auto s = weak.lock();
                       if (!s || role != rap::dialog_role::yes)
                           return;
                       const auto i = s->row_of(a.id);
                       if (!i)
                           return;
                       const auto at = std::ptrdiff_t(*i);
                       const ai_account gone = s->rows.accounts.entries[*i];
                       const row_state gone_state = s->rows.state[*i];
                       s->rows.accounts.entries.erase(s->rows.accounts.entries.begin() + at);
                       s->rows.state.erase(s->rows.state.begin() + at);
                       s->removed_ids.push_back(gone.id);
                       // The list first: the key goes only once no saved entry names it.
                       if (!s->save())
                       {
                           std::erase(s->removed_ids, gone.id);
                           s->rows.accounts.entries.insert(s->rows.accounts.entries.begin() + at, gone);
                           s->rows.state.insert(s->rows.state.begin() + at, gone_state);
                           s->reload(gone.id);
                           return;
                       }
                       s->release(gone);
                       s->set_status("Removed " + gone.name + ".");
                       // The row that took its place, or the one before it.
                       const auto& e = s->rows.accounts.entries;
                       s->reload(e.empty() ? std::string() : e[std::min(size_t(at), e.size() - 1)].id);
                   });
    }

    void set_draws_with(const std::string& id)
    {
        const auto* a = rows.accounts.find(id);
        if (!a || !draws(*a) || rows.accounts.default_id == id)
            return;
        rows.accounts.default_id = id;
        save();
        show_roles();
    }
    void set_plans_with(const std::string& id)
    {
        const auto* a = id.empty() ? nullptr : rows.accounts.find(id);
        if ((!id.empty() && (!a || !plans(*a))) || rows.accounts.plans_id == id)
            return;
        rows.accounts.plans_id = id;
        // "Nothing" is a choice: kept as written, not filled in again.
        save(false);
        show_roles();
    }

    // Names are how the list and Generate with AI tell entries apart, so a
    // saved entry's empty one isn't kept: the field just shows what was
    // typed until then. A new entry's is kept as typed, for Add.
    void set_name(std::string n)
    {
        const auto row = selected();
        if (!row)
            return;
        n = trim_ai_key(std::move(n));
        std::erase_if(n, [](char c) { return static_cast<unsigned char>(c) < 32; });
        auto& a = rows.accounts.entries[*row];
        if (rows.draft(*row))
        {
            a.name = std::move(n);
            rows.notify_changed(*row, 1);
            return;
        }
        if (n.empty() || n == a.name)
            return;
        a.name = std::move(n);
        save();
        rows.notify_changed(*row, 1);
        show_roles();
    }

    void rename_selected()
    {
        if (selected())
            entry_name->focus();
    }

    // Another entry for the same provider and key, to keep a second model at
    // hand: it shares the original's credential, which Remove keeps while
    // any entry still uses it.
    void duplicate_selected()
    {
        const auto row = selected();
        if (!row || rows.draft(*row))
            return;
        ai_account copy = rows.accounts.entries[*row];
        copy.id = fresh_id(copy.provider);
        const auto taken = [&](const std::string& n) { return std::ranges::any_of(rows.accounts.entries, [&](const auto& a) { return a.name == n; }); };
        std::string copy_name = copy.name + " (copy)";
        for (int n = 2; taken(copy_name); ++n)
            copy_name = copy.name + " (copy " + std::to_string(n) + ")";
        copy.name = copy_name;
        rows.accounts.entries.insert(rows.accounts.entries.begin() + std::ptrdiff_t(*row + 1), copy);
        rows.state.insert(rows.state.begin() + std::ptrdiff_t(*row + 1), {.status = rows.state[*row].status, .provider = copy.provider, .url = copy.base_url});
        save();
        set_status("Added " + copy.name + ": rename it and choose its model.");
        reload(copy.id);
        entry_name->focus();
    }

    rap::menu row_menu(std::optional<size_t> row)
    {
        if (!row || *row >= rows.accounts.entries.size())
            return {};
        list->select({*row});
        list->set_current(*row);
        show_form();
        const ai_account& a = rows.accounts.entries[*row];
        const bool draft = rows.draft(*row);
        return {{.label = "Re_name", .action = [this] { rename_selected(); }},
                {.label = "_Duplicate", .action = [this] { duplicate_selected(); }, .enabled = !draft && !adding},
                rap::menu_item::separator(),
                {.label = "Dra_w with this", .action = [this, id = a.id] { set_draws_with(id); }, .enabled = !draft && draws(a) && a.id != rows.accounts.default_id},
                {.label = "_Plan and review with this",
                 .action = [this, id = a.id] { set_plans_with(id); },
                 .enabled = !draft && plans(a) && a.id != rows.accounts.plans_id},
                rap::menu_item::separator(),
                {.label = "_Remove…", .action = [this] { remove_selected(); }}};
    }

    void set_model(const std::string& m)
    {
        const auto row = selected();
        if (!row || rows.draft(*row) || !draws(rows.accounts.entries[*row]) ||
            std::ranges::any_of(m, [](char c) { return static_cast<unsigned char>(c) < 32; }))
            return;
        rows.accounts.entries[*row].model = m;
        save();
        rows.notify_changed(*row, 1);
        show_roles();
    }

    void set_reasoning_model(const std::string& m)
    {
        const auto row = selected();
        if (!row || rows.draft(*row) || std::ranges::any_of(m, [](char c) { return static_cast<unsigned char>(c) < 32; }) ||
            m == rows.accounts.entries[*row].reasoning_model)
            return;
        rows.accounts.entries[*row].reasoning_model = m;
        save();  // the first entry given one becomes "Plans and reviews with"
        rows.notify_changed(*row, 1);
        show_roles();
    }

    // The provider, URL or key typed for the selected row.
    void edited_connection()
    {
        const auto row = selected();
        if (!row)
            return;
        auto& r = rows.state[*row];
        r.provider = chosen().id;
        r.url = url->text();
        r.key = key->text();
        if (rows.draft(*row))
        {
            // Shown in the list as it's chosen.
            rows.accounts.entries[*row].provider = r.provider;
            rows.accounts.entries[*row].base_url = trim_ai_key(r.url);
        }
        rows.notify_changed(*row, 1);
        update();
    }
};

}  // namespace

rap::node ai_providers_page(rap::ui& ui, std::function<rap::window*()> parent)
{
    using namespace rap::layout;
    using namespace rap::literals;
    auto st = std::make_shared<providers_state>(ui, std::move(parent));
    std::string unreadable;
    try
    {
        st->rows.accounts = configured_ai_accounts();
    }
    catch (const std::exception& e)
    {
        unreadable = std::string("Offcut couldn't read its AI provider list (") + e.what() + "), so it won't change it.";
    }
    for (const auto& a : st->rows.accounts.entries)
        st->rows.state.push_back({.provider = a.provider, .url = a.base_url});
    st->check(st->rows.accounts.entries);
    // The widgets' callbacks keep the state, which goes with the window; the
    // state keeps no widget alive, so there's no cycle.
    auto with = [st](auto f) { return [st, f] { f(*st); }; };
    auto edited = [weak = std::weak_ptr(st)](const auto&)
    {
        if (auto s = weak.lock(); s && s->list)
            s->edited_connection();
    };
    std::vector<std::string> kinds;
    for (const auto* p : st->kinds)
        kinds.push_back(p->name);
    const auto& first = *st->kinds.front();
    rap::node page = vbox{
        group{"Providers",
              vbox{
                  list{std::vector<rap::column>{{.title = "Name", .width = 20_ch},
                                              {.title = "Provider", .width = 22_ch},
                                              {.title = "Can", .width = 17_ch},
                                              {.title = "Model", .width = 20_ch},
                                              {.title = "Status", .width = 18_ch, .stretch = true}},
                       &st->rows}
                      .bind(st->list)
                      .selection(rap::selection_mode::single)
                      .on_selection_changed(with([](providers_state& s) { s.show_form(); }))
                      .on_activate([weak = std::weak_ptr(st)](size_t)
                                   {
                                       if (auto s = weak.lock())
                                           s->rename_selected();
                                   })
                      .on_context_menu(
                          [weak = std::weak_ptr(st)](std::optional<size_t> row)
                          {
                              auto s = weak.lock();
                              return s ? s->row_menu(row) : rap::menu{};
                          })
                      .tooltip("Select an entry to see and change it below; right-click for more.")
                      .stretch(),
                  hbox{button{"Add _new"}
                           .bind(st->add_new)
                           .tooltip("A new entry: choose its provider and paste its key below, then Add")
                           .on_click(with([](providers_state& s) { s.add_draft(); })),
                       button{"D_uplicate"}
                           .bind(st->duplicate)
                           .enabled(false)
                           .tooltip("Another entry with the same key or sign-in, to keep a second model at hand")
                           .on_click(with([](providers_state& s) { s.duplicate_selected(); })),
                       button{"_Remove…"}.bind(st->remove).enabled(false).on_click(with([](providers_state& s) { s.remove_selected(); })),
                       spacer{}},
              }}
            .stretch(),
        group{"Selected entry",
              vbox{
                  form{
                      {"Provider", drop_down{kinds, 0}.bind(st->kind).enabled(false).on_changed(
                                       [weak = std::weak_ptr(st)](int)
                                       {
                                           auto s = weak.lock();
                                           if (!s)
                                               return;
                                           // A URL that's one of the usual ones follows the provider.
                                           const auto typed = trim_ai_key(s->url->text());
                                           if (typed.empty() || std::ranges::any_of(ai_providers(), [&](const auto& p) { return p.base_url == typed; }))
                                               s->url->set_text(s->chosen().base_url);
                                           s->show_verify(false);
                                           s->edited_connection();
                                       })},
                      {"Name", entry{""}
                                   .bind(st->entry_name)
                                   .enabled(false)
                                   .placeholder("How the list and Generate with AI show it")
                                   .on_changed(
                                       [weak = std::weak_ptr(st)](const std::string& text)
                                       {
                                           if (auto s = weak.lock())
                                               s->set_name(text);
                                       })},
                      {"Server URL", entry{first.base_url}.bind(st->url).enabled(false).placeholder("http://127.0.0.1:8188/v1").on_changed(edited)},
                  }
                      .align_group("ai-providers"),
                  // A key, or for Sign in with ChatGPT the browser sign-in:
                  // two pages of one stack, so the group's height never changes.
                  stack{{"key",
                         form{
                             {"API key", hbox{entry{}
                                                  .bind(st->key)
                                                  .password()
                                                  .enabled(false)
                                                  .on_changed(edited)
                                                  .on_activate(with([](providers_state& s) { s.save_connection(); }))
                                                  .stretch(),
                                              label{"Make a key on " + first.name + "…"}.bind(st->key_link).link(
                                                  [weak = std::weak_ptr(st)]
                                                  {
                                                      if (auto s = weak.lock(); s && !s->chosen().key_page.empty())
                                                          rap::sys::open_url(s->chosen().key_page);
                                                  })}},
                             {"", label{first.key_hint}.bind(st->key_hint)},
                         }
                             .align_group("ai-providers")},
                        {"chatgpt",
                         form{
                             {"Account", hbox{button{"_Sign in with ChatGPT…"}
                                                  .bind(st->sign_in)
                                                  .tooltip("Opens your browser to approve Offcut; no password is typed here")
                                                  .on_click(with([](providers_state& s) { s.sign_in_selected(); })),
                                              button{"Stop"}.bind(st->sign_in_stop).visible(false).on_click(with(
                                                  [](providers_state& s) { s.stop_adding("Sign-in stopped."); })),
                                              spacer{}}},
                             {"", label{"Uses your ChatGPT Plus or Pro plan for planning and reviewing.\nIt can't draw: choose another provider to draw with."}},
                         }
                             .align_group("ai-providers")}}
                      .bind(st->credential),
                  form{
                      {"", hbox{button{"_Add"}.bind(st->save_button).enabled(false).on_click(with([](providers_state& s) { s.save_connection(); })),
                                button{"Stop"}.bind(st->stop).visible(false).on_click(with([](providers_state& s) { s.stop_adding(""); })),
                                button{"Re_vert"}
                                    .bind(st->revert)
                                    .enabled(false)
                                    .tooltip("Puts the provider, URL and key back as saved")
                                    .on_click(with([](providers_state& s) { s.revert_selected(); })),
                                label{unreadable.empty() ? std::string(" ") : unreadable}.bind(st->status).ellipsize().selectable().stretch(),
                                label{"Open OpenAI's organization settings…"}
                                    .bind(st->verify_link)
                                    .visible(false)
                                    .link([] { rap::sys::open_url("https://platform.openai.com/settings/organization/general"); })}},
                      {"Model", hbox{drop_down{}
                                         .bind(st->model)
                                         .enabled(false)
                                         .tooltip("The image model this entry draws with; kept as you choose it")
                                         .on_changed(
                                             [weak = std::weak_ptr(st)](int i)
                                             {
                                                 auto s = weak.lock();
                                                 const auto row = s ? s->selected() : std::nullopt;
                                                 if (!row || s->rows.draft(*row))
                                                     return;
                                                 auto items = s->rows.accounts.entries[*row].models;
                                                 const auto& m = s->rows.accounts.entries[*row].model;
                                                 if (!m.empty() && std::ranges::find(items, m) == items.end())
                                                     items.insert(items.begin(), m);
                                                 if (i >= 0 && i < int(items.size()))
                                                     s->set_model(items[size_t(i)]);
                                             })
                                         .stretch(),
                                     combo{{}, ""}
                                         .bind(st->typed_model)
                                         .visible(false)
                                         .tooltip("The image model this entry draws with, as the server names it; kept as you type it")
                                         .on_changed(
                                             [weak = std::weak_ptr(st)](const std::string& text)
                                             {
                                                 if (auto s = weak.lock())
                                                     s->set_model(trim_ai_key(text));
                                             })
                                         .stretch()}},
                      {"Reasoning model", combo{{}, ""}
                                              .bind(st->reasoning)
                                              .enabled(false)
                                              .on_changed(
                                                  [weak = std::weak_ptr(st)](const std::string& text)
                                                  {
                                                      if (auto s = weak.lock())
                                                          s->set_reasoning_model(trim_ai_key(text));
                                                  })},
                  }
                      .align_group("ai-providers"),
              }},
        group{"Auto uses",
              form{
                  {"Draws with", hbox{drop_down{}
                                          .bind(st->draws_with)
                                          .enabled(false)
                                          .tooltip("The entry whose image model Auto and Generate with AI draw with")
                                          .on_changed(
                                              [weak = std::weak_ptr(st)](int i)
                                              {
                                                  if (auto s = weak.lock(); s && i >= 0 && size_t(i) < s->draw_ids.size())
                                                      s->set_draws_with(s->draw_ids[size_t(i)]);
                                              })
                                          .stretch(),
                                      label{"Plans and reviews with"},
                                      drop_down{}
                                          .bind(st->plans_with)
                                          .enabled(false)
                                          .tooltip("The entry whose reasoning model plans each picture and reviews each drawing")
                                          .on_changed(
                                              [weak = std::weak_ptr(st)](int i)
                                              {
                                                  if (auto s = weak.lock(); s && i >= 0 && size_t(i) < s->plan_ids.size())
                                                      s->set_plans_with(s->plan_ids[size_t(i)]);
                                              })
                                          .stretch()}},
                  {"", label{" "}.bind(st->roles_note).ellipsize()},
              }
                  .align_group("ai-providers")},
        label{"Keys and sign-ins stay in Windows Credential Manager. Images are uploaded only when you confirm."}
            .wrap(),
    };
    // Once its widgets are made (the page is built lazily, so that's some
    // time after this): the drawing default selected, or with nothing set
    // up yet, a new entry ready to fill in. The timer goes with the page.
    st->first_show = ui.timer(30, true,
                              [weak = std::weak_ptr(st), readable = unreadable.empty()]
                              {
                                  auto s = weak.lock();
                                  if (!s || !s->list || s->shown)
                                      return;
                                  s->shown = true;
                                  if (s->rows.accounts.entries.empty() && readable)
                                      s->add_draft();
                                  else
                                      s->reload(s->rows.accounts.default_id);
                              });
    return page;
}
}  // namespace offcut
