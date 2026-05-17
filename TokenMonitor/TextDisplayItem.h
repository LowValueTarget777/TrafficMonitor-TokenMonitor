#pragma once

#include <string>

#include "PluginInterface.h"

class CTextDisplayItem : public IPluginItem
{
public:
    CTextDisplayItem(std::wstring item_name, std::wstring item_id, std::wstring label_text, std::wstring sample_text);

    void SetEnabled(bool enabled);
    void SetLabelText(const std::wstring& label_text);
    void SetValueText(const std::wstring& value_text);

    const wchar_t* GetItemName() const override;
    const wchar_t* GetItemId() const override;
    const wchar_t* GetItemLableText() const override;
    const wchar_t* GetItemValueText() const override;
    const wchar_t* GetItemValueSampleText() const override;

private:
    std::wstring item_name_;
    std::wstring item_id_;
    std::wstring label_text_;
    std::wstring value_text_;
    std::wstring sample_text_;
    bool enabled_ = true;
};
