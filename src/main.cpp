#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/binding/ButtonSprite.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>

#include "Circuit.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>

using namespace geode::prelude;

namespace {
struct Setup {
    circuit::Mapping mapping;
    circuit::Groups groups;
    bool hasRemapping = false;
    bool hasActions = false;
};

// Reserve existing numeric references as well as group memberships. This is
// conservative: other numeric properties may cause an otherwise free ID to be skipped.
std::set<int> usedIds(LevelEditorLayer* editor) {
    std::set<int> result;
    for (auto* obj : CCArrayExt<GameObject*>(editor->getAllObjects())) {
        auto data = obj->getSaveString(editor);
        for (std::size_t pos = 0; pos < data.size();) {
            pos = data.find_first_of("0123456789", pos);
            if (pos == data.npos) break;
            auto end = data.find_first_not_of("0123456789", pos);
            if (end == data.npos) end = data.size();
            int id = 0;
            auto [ptr, error] = std::from_chars(data.data() + pos, data.data() + end, id);
            if (error == std::errc{} && id >= 1 && id <= 9999) result.insert(id);
            pos = end;
        }
    }
    return result;
}

class VariablesPopup : public Popup {
    EditorUI* m_editor = nullptr;
    std::vector<Setup>* m_setups = nullptr;
    std::vector<std::string>* m_draft = nullptr;
    std::vector<TextInput*> m_inputs;
    TextInput *m_original1, *m_original2, *m_targets1, *m_targets2;
    TextInput *m_value1, *m_value2, *m_action;
    TextInput *m_startItem1, *m_startItem2, *m_actionItem, *m_remapItem1, *m_remapItem2, *m_remapItem3;
    std::vector<CCNode*> m_startPage;
    std::vector<CCNode*> m_remapPage;
    std::vector<CCNode*>* m_buildingPage = nullptr;
    CCLabelBMFont* m_status = nullptr;

    void label(char const* name, float x, float y, float scale = .4f) {
        auto* node = CCLabelBMFont::create(name, "bigFont.fnt");
        node->setScale(scale);
        node->setAnchorPoint({0.f, .5f});
        node->setPosition({x, y});
        m_mainLayer->addChild(node, 2);
        m_buildingPage->push_back(node);
    }

    TextInput* input(float x, float y, float width, char const* value, bool list = false) {
        auto* node = TextInput::create(width, list ? "Groups" : "Value");
        node->setFilter(list ? "0123456789-, " : "0123456789");
        node->setString(value);
        node->setScale(.75f);
        node->setPosition({x, y});
        m_mainLayer->addChild(node, 2);
        m_buildingPage->push_back(node);
        m_inputs.push_back(node);
        return node;
    }

    void button(char const* name, float x, float y, SEL_MenuHandler handler) {
        auto* sprite = ButtonSprite::create(name, .55f);
        auto* item = CCMenuItemSpriteExtra::create(sprite, this, handler);
        item->setPosition({x, y});
        m_buttonMenu->addChild(item);
        if (m_buildingPage) m_buildingPage->push_back(item);
    }

    circuit::Mapping mapping(bool remapping) const {
        circuit::Mapping map{
            circuit::number(m_original1->getString()), circuit::number(m_original2->getString()),
            circuit::list(m_targets1->getString()), circuit::list(m_targets2->getString()),
            circuit::number((remapping ? m_remapItem1 : m_startItem1)->getString()),
            circuit::number((remapping ? m_remapItem2 : m_startItem2)->getString()),
            circuit::number((remapping ? m_remapItem3 : m_actionItem)->getString())
        };
        if (map.targets1.empty()) throw std::runtime_error("Enter at least one Item 1 target group.");
        if (map.original1 == map.original2)
            throw std::runtime_error("Use different original IDs for the two variables.");
        if (map.item1 == map.item2)
            throw std::runtime_error("Use a different Item ID for each variable.");
        if (map.item3 == map.item1 || map.item3 == map.item2)
            throw std::runtime_error("Use an Action Item ID different from both variable Item IDs.");
        if (map.item3 == map.original1 || map.item3 == map.original2)
            throw std::runtime_error("An original group ID would remap the Action Item ID.");
        if (map.original1 == map.item2)
            throw std::runtime_error("Variable 1's original group ID would remap the Variable 2 Item ID.");
        for (int id : map.targets1) {
            if (id == map.original2)
                throw std::runtime_error("Item 1 targets cannot include Item 2's original ID.");
        }
        for (int id : map.targets2) {
            if (id == map.original1)
                throw std::runtime_error("Item 2 targets cannot include Item 1's original ID.");
        }
        return map;
    }

    void status(std::string const& message) {
        m_status->setString(message.c_str());
    }

    void generate(bool makeRemapping) {
        try {
            auto map = mapping(makeRemapping);
            auto& setups = *m_setups;
            auto match = std::find_if(setups.rbegin(), setups.rend(), [&](Setup const& setup) {
                return setup.mapping == map && (makeRemapping
                    ? setup.hasActions && !setup.hasRemapping
                    : setup.hasRemapping && !setup.hasActions);
            });

            Setup setup;
            if (match != setups.rend()) {
                setup = *match;
            } else {
                auto reserved = usedIds(m_editor->m_editorLayer);
                for (auto const& existing : setups) {
                    auto const& g = existing.groups;
                    reserved.insert({g.start, g.first, g.second, g.dispatch, g.cleanup, g.action});
                    reserved.insert(g.branches1.begin(), g.branches1.end());
                    reserved.insert(g.branches2.begin(), g.branches2.end());
                }
                setup = Setup{map, circuit::allocate(map, std::move(reserved))};
            }
            auto size = CCDirector::sharedDirector()->getWinSize();
            auto origin = m_editor->m_editorLayer->m_objectLayer->convertToNodeSpace(
                {size.width * .35f, size.height * .35f}
            );
            int x = std::max(0, static_cast<int>(std::floor(origin.x / 30.f)) * 30);
            int y = std::max(0, static_cast<int>(std::floor(origin.y / 30.f)) * 30);
            circuit::Objects batch;
            if (makeRemapping) {
                batch = circuit::remapping(map, setup.groups, x, y);
                setup.hasRemapping = true;
            } else {
                int first = circuit::number(m_value1->getString(), 1, static_cast<int>(map.targets1.size()));
                int second = circuit::number(m_value2->getString(), 0, static_cast<int>(map.targets2.size()));
                int action = circuit::number(m_action->getString());
                batch = circuit::actions(map, setup.groups, first, second, action, x, y);
                setup.hasActions = true;
            }

            auto* objects = m_editor->pasteObjects(batch.data, false, false);
            if (!objects || objects->count() != static_cast<unsigned>(batch.count))
                throw std::runtime_error("The editor did not paste every trigger. Check the current editor layer.");

            if (makeRemapping) {
                auto lastRemap = std::find_if(setups.rbegin(), setups.rend(),
                    [](Setup const& existing) { return existing.hasRemapping; });
                circuit::Mapping defaults;
                auto const& prior = lastRemap == setups.rend() ? defaults : lastRemap->mapping;
                auto refreshDefault = [](TextInput* field, int oldId, int newId) {
                    if (field->getString() == std::to_string(oldId))
                        field->setString(std::to_string(newId));
                };
                refreshDefault(m_startItem1, prior.item1, map.item1);
                refreshDefault(m_startItem2, prior.item2, map.item2);
                refreshDefault(m_actionItem, prior.item3, map.item3);
            }
            auto message = "Placed " + std::to_string(batch.count) + " triggers. Start group "
                + std::to_string(setup.groups.start) + ".";
            if (!setup.hasActions) message += " Generate Start + Actions to link this pair.";
            if (!setup.hasRemapping) message += " Generate Remapping to link this pair.";
            if (match != setups.rend() && !makeRemapping) {
                *match = std::move(setup);
            } else {
                if (match != setups.rend()) setups.erase(std::prev(match.base()));
                setups.push_back(std::move(setup));
            }
            Notification::create(message, NotificationIcon::Success)->show();
            onClose(nullptr);
        } catch (std::exception const& error) {
            FLAlertLayer::create("Group Variables", error.what(), "OK")->show();
        }
    }

    void onRemapping(CCObject*) { generate(true); }
    void onActions(CCObject*) { generate(false); }
    void showPage(bool remapping) {
        for (auto* node : m_startPage) node->setVisible(!remapping);
        for (auto* node : m_remapPage) node->setVisible(remapping);
    }

    void onStartPage(CCObject*) { showPage(false); }
    void onRemapPage(CCObject*) { showPage(true); }

    bool init(EditorUI* editor, std::vector<Setup>* setups, std::vector<std::string>* draft) {
        if (!Popup::init(382.f, 272.f)) return false;
        m_editor = editor;
        m_setups = setups;
        m_draft = draft;
        setTitle("Group Variables");
        m_buttonMenu->ignoreAnchorPointForPosition(true);
        m_buttonMenu->setPosition({0, 0});
        button("Start + Actions", 103, 219, menu_selector(VariablesPopup::onStartPage));
        button("Remapping", 272, 219, menu_selector(VariablesPopup::onRemapPage));

        m_buildingPage = &m_startPage;
        label("Item ID", 145, 183);
        label("Start Value", 249, 183);
        label("Variable 1", 37, 158);
        label("Variable 2", 37, 129);
        label("Action", 37, 100);
        m_startItem1 = input(169, 158, 70, "1");
        m_startItem2 = input(169, 129, 70, "2");
        m_actionItem = input(169, 100, 70, "3");
        m_value1 = input(283, 158, 70, "3");
        m_value2 = input(283, 129, 70, "0");
        m_action = input(283, 100, 70, "1");
        label("Use a different Item ID for the action.", 26, 73, .34f);
        label("Variable 2 is optional. Use 0 to skip it.", 26, 60, .34f);
        button("Generate Start + Actions", 191, 22, menu_selector(VariablesPopup::onActions));

        m_buildingPage = &m_remapPage;
        label("Item ID", 80, 174);
        label("Original ID", 145, 174);
        label("Target groups", 242, 174);
        label("Variable 1", 9, 140, .34f);
        label("Variable 2", 9, 100, .34f);
        m_remapItem1 = input(102, 140, 59, "1");
        m_remapItem2 = input(102, 100, 59, "2");
        m_original1 = input(169, 140, 67, "100");
        m_original2 = input(169, 100, 67, "101");
        m_targets1 = input(281, 140, 193, "11-15", true);
        m_targets2 = input(281, 100, 193, "11-15", true);
        label("Variable 3", 9, 68, .34f);
        m_remapItem3 = input(102, 68, 59, "3");
        label("Action Item ID for cleanup", 144, 68, .34f);
        button("Generate Remapping", 191, 22, menu_selector(VariablesPopup::onRemapping));
        m_buildingPage = nullptr;

        m_status = CCLabelBMFont::create("", "bigFont.fnt");
        m_status->setScale(.35f);
        m_status->setPosition({191, 46});
        m_mainLayer->addChild(m_status, 2);
        if (!m_setups->empty()) {
            auto const& previous = m_setups->back();
            if (!previous.hasRemapping) status("Start + Actions placed. Generate Remapping next.");
            else if (!previous.hasActions) status("Remapping placed. Generate Start + Actions next.");
            else status("Pair complete. Generate either half to start another pair.");
        } else {
            status("Place either half first.");
        }
        if (m_draft->size() == m_inputs.size()) {
            for (std::size_t i = 0; i < m_inputs.size(); ++i)
                m_inputs[i]->setString((*m_draft)[i]);
        }
        showPage(false);
        return true;
    }

public:
    void onClose(CCObject* sender) override {
        m_draft->clear();
        for (auto* input : m_inputs) m_draft->push_back(input->getString());
        Popup::onClose(sender);
    }

    static VariablesPopup* create(EditorUI* editor, std::vector<Setup>* setups,
                                  std::vector<std::string>* draft) {
        auto* popup = new VariablesPopup;
        if (popup->init(editor, setups, draft)) {
            popup->autorelease();
            return popup;
        }
        delete popup;
        return nullptr;
    }
};
}

class $modify(GroupVariablesEditor, EditorUI) {
    struct Fields {
        std::vector<Setup> setups;
        std::vector<std::string> draft;
    };

    bool init(LevelEditorLayer* layer) {
        if (!EditorUI::init(layer)) return false;
        auto* menu = CCMenu::create();
        menu->setID("group-variables-menu"_spr);
        auto* background = CCLayerColor::create({25, 45, 71, 255}, 21.f, 21.f);
        background->ignoreAnchorPointForPosition(false);
        auto* face = CCLayerColor::create({53, 99, 148, 255}, 19.f, 19.f);
        face->setPosition({1.f, 1.f});
        background->addChild(face);
        auto* glyph = CCLabelTTF::create("GV", "Arial", 10.f);
        glyph->setPosition({10.5f, 10.5f});
        background->addChild(glyph);
        auto* item = CCMenuItemSpriteExtra::create(
            background,
            this, menu_selector(GroupVariablesEditor::onGroupVariables)
        );
        menu->addChild(item);
        addChild(menu, 10);
        auto size = CCDirector::sharedDirector()->getWinSize();
        menu->setPosition({73.f, size.height - 50.f});
        if (m_playbackBtn) {
            auto rightEdge = m_playbackBtn->getContentSize().width / 2.f;
            auto world = m_playbackBtn->convertToWorldSpaceAR({rightEdge, 0.f});
            auto anchor = convertToNodeSpace(world);
            menu->setPosition({anchor.x + 14.f, anchor.y});
        } else if (m_undoBtn) {
            auto world = m_undoBtn->convertToWorldSpaceAR({0.f, 0.f});
            auto anchor = convertToNodeSpace(world);
            menu->setPosition({anchor.x, anchor.y - 24.f});
        }
        return true;
    }

    void onGroupVariables(CCObject*) {
        if (auto* popup = VariablesPopup::create(this, &m_fields->setups, &m_fields->draft)) popup->show();
    }
};
